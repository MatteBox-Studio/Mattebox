#include <QtTest>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QDir>
#include <QPainter>
#include <QTemporaryDir>
#include <QPixmapCache>
#include <QEnterEvent>
#include <QVBoxLayout>
#include <cmath>
#include "runtime/runtime_paths.h"
#include "runtime/process_stats_backend.h"
#include "ui/controls/action_button.h"
#include "ui/controls/side_navigation.h"
#include "ui/controls/popup_surface.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_spectrum.h"
#include "ui/windows/template_window.h"

class GlassButtonTest final : public QObject {
    Q_OBJECT
    QTemporaryDir m_root;
    static QImage paint(qreal dpr,const PixelPaint::ButtonState &state,QColor *foreground=nullptr,
                        PixelPaint::ButtonMaterial material=PixelPaint::ButtonMaterial::Glass){
        QImage image(QSize(qRound(180*dpr),qRound(44*dpr)),QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);
        QPainter p(&image);
        const auto text=PixelPaint::glassButton(p,QRectF(2,2,176,40),Theme::dp(6),Theme::accent,state,material);
        if(foreground)*foreground=text;
        return image;
    }
    static qreal luminance(const QColor &color){
        const auto linear=[](qreal c){return c<=.04045?c/12.92:std::pow((c+.055)/1.055,2.4);};
        return .2126*linear(color.redF())+.7152*linear(color.greenF())+.0722*linear(color.blueF());
    }
private slots:
    void dangerFlatHoverBrightensAndPressStaysDark(){
        QImage image(100,48,QImage::Format_ARGB32_Premultiplied);QPainter painter(&image);
        const auto paint=[&](bool hovered,bool pressed,bool active=false){return ActionButton::paintFlat(painter,QRectF(4,4,92,40),ActionButton::Appearance::Danger,true,hovered,pressed,active);};
        QCOMPARE(paint(false,false),Theme::dangerColor());
        QCOMPARE(paint(true,false),Theme::dangerColor().lighter(108));
        QCOMPARE(paint(false,false,true),Theme::dangerColor().lighter(108));
        QCOMPARE(paint(true,true),Theme::dangerColor().darker(120));
        QVERIFY(Theme::relativeLuminance(paint(true,false))>Theme::relativeLuminance(paint(false,false)));
    }
    void primaryFlatSeparatesIdleHoverAndPress(){
        const bool previous=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previous);});
        for(bool night:{false,true}){
            Theme::setDark(night);
            QImage image(100,48,QImage::Format_ARGB32_Premultiplied);
            QPainter painter(&image);
            const auto paint=[&](bool hovered,bool pressed,bool active=false,bool enabled=true){
                ActionButton::paintFlat(painter,QRectF(4,4,92,40),ActionButton::Appearance::Primary,enabled,hovered,pressed,active);
                return image.pixelColor(50,24);
            };
            const auto idle=Theme::accent.darker(120);
            QCOMPARE(paint(false,false).rgba(),idle.rgba());
            QCOMPARE(paint(true,false).rgba(),Theme::accent.rgba());
            QCOMPARE(paint(false,false,true).rgba(),Theme::accent.rgba());
            QCOMPARE(paint(true,true).rgba(),idle.darker(110).rgba());
            QCOMPARE(paint(false,false,false,false).rgba(),Theme::disabledButtonFillColor(Theme::accent).rgba());
            for(bool hovered:{false,true})for(bool pressed:{false,true})
                QCOMPARE(Theme::navigationFill(true,hovered,pressed).rgba(),paint(hovered,pressed).rgba());
        }
    }
    void borderOnlyPreservesTheBackgroundEvenWhilePressed(){
        QImage image(100,48,QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        const auto fill=ActionButton::paintFlat(painter,QRectF(4,4,92,40),
            ActionButton::Appearance::BorderOnly,true,true,true);
        painter.end();
        QCOMPARE(fill.alpha(),0);
        QCOMPARE(image.pixelColor(50,24).alpha(),0);
        QVERIFY(image.pixelColor(50,4).alpha()>0);
    }

    void initTestCase(){
        QVERIFY(m_root.isValid());QVERIFY(RuntimePaths::initialize(m_root.path(),false));
        Theme::initializePreferences();
    }
    void statesThemesDpiAndContrast(){
        const auto previousAccent=Theme::accent;const auto previousDark=Theme::dark;
        const auto restore=qScopeGuard([&]{Theme::setDark(previousDark);Theme::accent=previousAccent;});
        for(bool dark:{false,true})for(qreal dpr:{1.,1.25,1.5,2.}){
            Theme::setDark(dark);
            for(const char *accent:{"#106ebe","#7549ac","#609680","#ffff00","#ffffff","#000000"}){
                Theme::accent=QColor(accent);
                for(bool emphasized:{false,true}){
                    PixelPaint::ButtonState state;state.emphasized=emphasized;
                    const auto idle=paint(dpr,state);
                    state.hovered=true;const auto hover=paint(dpr,state);QVERIFY(hover!=idle);
                    state.pressed=true;const auto pressed=paint(dpr,state);QVERIFY(pressed!=hover);
                    state.hovered=false;state.pressed=false;state.selected=true;
                    const auto selected=paint(dpr,state);
                    QVERIFY2(selected!=idle,qPrintable(QString("selected %1 dark=%2 emphasized=%3").arg(accent).arg(dark).arg(emphasized)));
                    for(int mode=0;mode<5;++mode){
                        state={mode!=4,mode==1,mode==2,mode==3,emphasized};
                        QColor text;const auto image=paint(dpr,state,&text);
                        QCOMPARE(image.pixelColor(0,0).alpha(),0);
                        QCOMPARE(image.pixelColor(image.width()-1,image.height()/2).alpha(),0);
                        const auto centre=image.pixelColor(qRound(90*dpr),qRound(22*dpr));
                        const auto upper=image.pixelColor(qRound(94.4*dpr),qRound(12*dpr));
                        const auto lower=image.pixelColor(qRound(85.6*dpr),qRound(32*dpr));
                        for(auto channel:{&QColor::red,&QColor::green,&QColor::blue}){
                            QVERIFY(qAbs((upper.*channel)()-(centre.*channel)())<=6);
                            QVERIFY(qAbs((lower.*channel)()-(centre.*channel)())<=6);
                        }
                        for(qreal y:{.30,.50,.70}){
                          for(qreal x:{.20,.50,.80}){
                            const auto fill=image.pixelColor(qRound(180*x*dpr),qRound(44*y*dpr));
                            const auto a=luminance(text);
                          for(const auto &background:{Theme::surface,Theme::background}){
                            const qreal alpha=fill.alphaF();
                            const QColor composite=QColor::fromRgbF(fill.redF()*alpha+background.redF()*(1-alpha),
                                fill.greenF()*alpha+background.greenF()*(1-alpha),fill.blueF()*alpha+background.blueF()*(1-alpha));
                            const auto b=luminance(composite);
                            QVERIFY2((qMax(a,b)+.05)/(qMin(a,b)+.05)>=4.5,
                                qPrintable(QString("contrast %1 dark=%2 mode=%3").arg(accent).arg(dark).arg(mode)));
                          }
                          }
                        }
                    }
                }
            }
        }
    }
    void clearMaterialPreservesTheActualBackdrop(){
        const bool oldDark=Theme::dark;const auto oldAccent=Theme::accent;
        const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);Theme::accent=oldAccent;});
        for(bool dark:{false,true})for(qreal dpr:{1.,1.25,1.5,2.}){
            Theme::setDark(dark);
            for(const char *accent:{"#106ebe","#7549ac","#609680","#ffff00","#ffffff","#000000"}){
                Theme::accent=QColor(accent);
                for(bool emphasized:{false,true}){
                    QImage idle;
                    for(int mode=0;mode<5;++mode){
                        const PixelPaint::ButtonState state{mode!=4,mode==1,mode==2,mode==3,emphasized};
                        QColor foreground;const auto image=paint(dpr,state,&foreground,PixelPaint::ButtonMaterial::ClearGlass);
                        if(mode==0)idle=image;else QVERIFY(image!=idle);
                        QCOMPARE(image.pixelColor(0,0).alpha(),0);
                        QCOMPARE(image.pixelColor(qRound(90*dpr),qRound(22*dpr)).alpha(),0);
                        QCOMPARE(foreground,state.enabled?Theme::text:Theme::disabledTextColor());
                        for(bool alternate:{false,true}){
                            QImage backdrop(image.size(),image.format());backdrop.setDevicePixelRatio(dpr);
                            backdrop.fill(alternate?Theme::surface:Theme::background);
                            QPainter painter(&backdrop);
                            painter.fillRect(QRectF(60,8,25,28),alternate?QColor("#b03060"):QColor("#30b090"));
                            const auto before=backdrop.copy();painter.drawImage(QPointF(0,0),image);painter.end();
                            for(int y=qRound(16*dpr);y<qRound(28*dpr);++y)
                                for(int x=qRound(20*dpr);x<qRound(160*dpr);++x)
                                    QCOMPARE(backdrop.pixel(x,y),before.pixel(x,y));
                            QVERIFY(backdrop!=before);
                        }
                    }
                }
            }
        }
    }
    void materialPreservesGeometryAndActionSemantics(){
        const int scale=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(scale);});
        for(int zoom:{85,100,125,150,200})for(auto material:{PixelPaint::ButtonMaterial::Glass,PixelPaint::ButtonMaterial::ClearGlass}){
            Theme::setScalePercent(zoom);QAction action("Create");action.setCheckable(true);
            ActionButton button(&action,"plus",192,nullptr,ActionButton::Appearance::Primary);
            const auto size=button.sizeHint();button.setMaterial(material);
            QCOMPARE(button.sizeHint(),size);QCOMPARE(button.material(),material);
            button.show();QVERIFY(QTest::qWaitForWindowExposed(&button));
            QSignalSpy triggered(&action,&QAction::triggered);
            QTest::mouseClick(&button,Qt::LeftButton);QCOMPARE(triggered.count(),1);QVERIFY(action.isChecked());
            QTest::keyClick(&button,Qt::Key_Space);QCOMPARE(triggered.count(),2);QVERIFY(!action.isChecked());
            action.setEnabled(false);QTest::mouseClick(&button,Qt::LeftButton);QCOMPARE(triggered.count(),2);
            QCOMPARE(button.sizeHint(),size);QVERIFY(!button.isEnabled());
            action.setEnabled(true);button.setPopupActive(true);button.setPopupActive(false);
            button.setMaterial(PixelPaint::ButtonMaterial::Flat);QCOMPARE(button.sizeHint(),size);
        }
    }
    void opticalColorsShareTheHomeSpectrumWithoutGrayWash(){
        const auto old=Theme::accent;const bool oldDark=Theme::dark;Theme::accent=QColor("#106ebe");
        const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);Theme::accent=old;});
        const auto spectrum=Theme::accentSpectrum(Theme::accent);
        const std::array<qreal,4> shifts={0.,-.10,.085,.21};
        for(size_t i=0;i<spectrum.size();++i)
            QCOMPARE(spectrum[i],QColor::fromHsvF(std::fmod(Theme::accent.hsvHueF()+shifts[i]+1,1.),Theme::accent.hsvSaturationF(),1.));
        for(bool dark:{false,true}){
            Theme::setDark(dark);const auto image=paint(1,{true,false,false,false,true});
            QVERIFY(qAbs(image.pixelColor(90,22).alphaF()-(dark?.50:.70))<.005);
            const auto left=image.pixelColor(20,30),right=image.pixelColor(155,32);
            for(const auto &color:{left,right}){
                QVERIFY(color.hsvSaturationF()>(dark?.30:0.));
                QVERIFY(color.hsvSaturationF()<(dark?.80:.35));
                QVERIFY2(qAbs(std::remainder(color.hsvHueF()-Theme::accent.hsvHueF(),1.))<.10,
                    "Iridescence must remain subordinate to the normal button's theme hue");
            }
            const qreal red=left.redF()-right.redF(),green=left.greenF()-right.greenF(),blue=left.blueF()-right.blueF();
            QVERIFY(red*red+green*green+blue*blue>.003);
            const qreal face=luminance(image.pixelColor(90,22));
            QVERIFY2(dark?(face>.025&&face<.16):(face>.75&&face<.98),
                "The filled face must follow the theme tone instead of becoming a neon accent block");
            if(!dark){
                const auto fill=image.pixelColor(20,22);const auto background=Theme::background;
                const qreal alpha=fill.alphaF();
                const QColor composite=QColor::fromRgbF(fill.redF()*alpha+background.redF()*(1-alpha),
                    fill.greenF()*alpha+background.greenF()*(1-alpha),fill.blueF()*alpha+background.blueF()*(1-alpha));
                QVERIFY2(luminance(composite)>luminance(background)+.01,
                    "The near-white start must remain brighter than the page after the 70-percent face is composited");
            }
            qreal peak=0;
            for(int y=3;y<11;++y)for(int x=3;x<40;++x)
                peak=qMax(peak,Theme::relativeLuminance(image.pixelColor(x,y)));
            QVERIFY(peak>Theme::relativeLuminance(Theme::background));
        }
    }
    void opticalLipHasThicknessAndThemesStayDistinct(){
        const bool oldDark=Theme::dark;const auto oldAccent=Theme::accent;
        const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);Theme::accent=oldAccent;});
        QImage day,night;
        for(bool dark:{false,true}){
            Theme::setDark(dark);Theme::accent=QColor("#106ebe");
            const auto image=paint(1,{true,false,false,false,true});
            int separation=0;
            for(int y=3;y<11;++y)for(int x=4;x<55;++x){
                const auto edge=image.pixelColor(x,y),face=image.pixelColor(x,22);
                separation=qMax(separation,qMax(qAbs(edge.red()-face.red()),qMax(qAbs(edge.green()-face.green()),qAbs(edge.blue()-face.blue()))));
            }
            QVERIFY2(separation>18,"Directional reflection must remain visible without a shaded border band");
            QVERIFY(image.pixelColor(90,22).alpha()<255);
            qreal highlight=0;int brightPixels=0;
            for(int y=3;y<11;++y)for(int x=4;x<55;++x){
                const qreal light=luminance(image.pixelColor(x,y));
                highlight=qMax(highlight,light);if(light>.75)++brightPixels;
            }
            QVERIFY2(highlight>.85,"The directional highlight must be visibly luminous, not a dull edge tint");
            QVERIFY2(brightPixels>=6,"The highlight must extend into the optical lip, not become a single white pixel");
            const auto clear=paint(1,{true,false,false,false,true},nullptr,PixelPaint::ButtonMaterial::ClearGlass);
            int reflectionPeak=0;
            for(int y=0;y<clear.height();++y)for(int x=0;x<clear.width();++x)
                reflectionPeak=qMax(reflectionPeak,clear.pixelColor(x,y).alpha());
            QVERIFY(reflectionPeak-clear.pixelColor(175,22).alpha()>64);
            if(dark)night=image;else day=image;
        }
        QVERIFY(day!=night);
        QVERIFY(luminance(day.pixelColor(90,22))>luminance(night.pixelColor(90,22))+.01);
    }
    void originalVariantsRemainPixelIdenticalAfterGlass(){
        const bool oldDark=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);});
        const auto capture=[](QWidget &widget){QImage image(widget.size(),QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);widget.render(&image);return image;};
        for(bool dark:{false,true}){
            Theme::setDark(dark);
            for(auto appearance:{ActionButton::Appearance::Plain,ActionButton::Appearance::Primary,
                                 ActionButton::Appearance::Outline,ActionButton::Appearance::Danger})
              for(auto density:{ActionButton::Density::Standard,ActionButton::Density::Compact,
                                ActionButton::Density::TitleBar,ActionButton::Density::Caption})
                for(int state=0;state<3;++state){
                    QAction action("Original");ActionButton button(&action,"plus",140,nullptr,appearance,density);
                    button.setEnabled(state!=2);button.setDown(state==1);
                    const auto before=capture(button);const auto geometry=button.size();
                    button.setMaterial(PixelPaint::ButtonMaterial::Glass);QVERIFY(capture(button)!=before);
                    button.setMaterial(PixelPaint::ButtonMaterial::ClearGlass);QVERIFY(capture(button)!=before);
                    button.setMaterial(PixelPaint::ButtonMaterial::Flat);
                    QCOMPARE(capture(button),before);QCOMPARE(button.size(),geometry);
                }
            SideNavigation navigation;navigation.resize(180,240);
            for(bool collapsed:{false,true})for(int page=0;page<3;++page){
                navigation.setCollapsed(collapsed);navigation.setCurrentPage(page);
                const auto before=capture(navigation);
                navigation.setMaterial(PixelPaint::ButtonMaterial::Glass);QVERIFY(capture(navigation)!=before);
                navigation.setMaterial(PixelPaint::ButtonMaterial::ClearGlass);QVERIFY(capture(navigation)!=before);
                navigation.setMaterial(PixelPaint::ButtonMaterial::Flat);QCOMPARE(capture(navigation),before);
            }
        }
    }
    void highlightsHaveAnInwardNonlinearTailAndSurviveCacheEviction(){
        const bool oldDark=Theme::dark;const auto oldAccent=Theme::accent;
        const int budget=QPixmapCache::cacheLimit();
        const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);Theme::accent=oldAccent;QPixmapCache::setCacheLimit(budget);});
        Theme::setDark(true);Theme::accent=QColor("#106ebe");
        const auto image=paint(1,{true,false,false,false,true});
        const qreal face=luminance(image.pixelColor(150,26));
        const qreal inner=luminance(image.pixelColor(150,34));
        const qreal outer=luminance(image.pixelColor(150,39));
        QVERIFY2(inner>face+.006,"Reflection must extend inside the face, not collapse into a narrow outline");
        QVERIFY(outer>inner+.015);
        for(qreal dpr:{1.,1.25,1.5,2.}){
            const auto clear=paint(dpr,{true,false,false,false,true},nullptr,PixelPaint::ButtonMaterial::ClearGlass);
            int previous=clear.pixelColor(qRound(150*dpr),qRound(34*dpr)).alpha();
            for(int y=qRound(34*dpr)+1;y<=qRound(39*dpr);++y){
                const int next=clear.pixelColor(qRound(150*dpr),y).alpha();
                QVERIFY2(next>=previous-1,"The inward reflection tail must fade smoothly, not form an inner rim");
                QVERIFY2(next-previous<=56,"No hard alpha step is allowed inside the optical reflection");
                previous=next;
            }
        }
        for(auto material:{PixelPaint::ButtonMaterial::Glass,PixelPaint::ButtonMaterial::ClearGlass}){
            const auto before=paint(2,{true,true,false,true,true},nullptr,material);
            const auto accent=Theme::accent;
            for(int variant=0;variant<80;++variant){Theme::accent=QColor::fromHsv(variant*4,200,200);paint(2,{true,true,false,true,true},nullptr,material);}
            Theme::accent=accent;
            QVERIFY(PixelPaint::materialCacheBytes()<=2*1024*1024);
            QCOMPARE(paint(2,{true,true,false,true,true},nullptr,material),before);
        }
    }
    void dayPrimaryReflectionMovesAwayFromTheBrightFaceStart(){
        const bool oldDark=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);});
        Theme::setDark(false);
        const auto image=paint(1,{true,false,false,false,true},nullptr,PixelPaint::ButtonMaterial::ClearGlass);
        int peak=0;QPoint position;
        for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
            if(image.pixelColor(x,y).alpha()>peak){peak=image.pixelColor(x,y).alpha();position={x,y};}
        QVERIFY(peak>220);QVERIFY(position.x()>image.width()/2);QVERIFY(position.y()>image.height()/2);
    }
    void referenceSizedProof(){
        const QString output=qEnvironmentVariable("CRF_GLASS_PREVIEW_DIR");if(output.isEmpty())return;
        const QImage reference(qEnvironmentVariable("CRF_GLASS_REFERENCE"));
        const bool oldDark=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);});
        for(bool dark:{false,true}){
            Theme::setDark(dark);QImage sheet(720,350,QImage::Format_ARGB32_Premultiplied);sheet.fill(Theme::background);
            QPainter painter(&sheet);painter.setFont(Theme::font(13));painter.setPen(Theme::text);
            painter.drawText(20,24,"Reference, native size");painter.drawText(180,24,"Glass, native size");
            if(!reference.isNull()){
                painter.drawImage(QRectF(20,42,100,48),reference,QRectF(598,62,100,48));
                painter.drawImage(QRectF(20,128,48,48),reference,QRectF(6,235,48,48));
            }
            PixelPaint::glassButton(painter,QRectF(180,42,100,48),6,QColor("#106ebe"),{true,false,false,false,true});
            PixelPaint::glassButton(painter,QRectF(180,128,48,48),6,QColor("#106ebe"),{true,false,false,true,false});
            painter.drawText(340,24,"Same material, larger inspection");
            painter.save();painter.translate(340,42);painter.scale(3,3);
            PixelPaint::glassButton(painter,QRectF(0,0,100,48),6,QColor("#106ebe"),{true,false,false,false,true});painter.restore();
            const QStringList labels={"Idle","Hover","Pressed","Selected","Disabled"};
            for(int i=0;i<5;++i){const int x=20+i*138;
                painter.setPen(Theme::text);painter.drawText(x,242,labels[i]);
                PixelPaint::glassButton(painter,QRectF(x,256,120,48),6,QColor("#106ebe"),{i!=4,i==1,i==2,i==3,true});}
            painter.end();QVERIFY(QDir().mkpath(output));
            QVERIFY(sheet.save(output+(dark?"/comparison-night.png":"/comparison-day.png")));
        }
    }
    void actualControlsTrackHoverPressSelectionAndFocus(){
        const bool oldDark=Theme::dark;const int oldScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);Theme::setScalePercent(oldScale);});
        Theme::setScalePercent(100);
        const auto capture=[](QWidget &widget){QImage image(widget.size(),QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);widget.render(&image,QPoint(),QRegion(),QWidget::DrawChildren);return image;};
        const auto leave=[](QWidget &widget){QEvent event(QEvent::Leave);QApplication::sendEvent(&widget,&event);};
        const auto enter=[](QWidget &widget){const QPoint point=widget.rect().center();
            QMouseEvent move(QEvent::MouseMove,point,widget.mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(&widget,&move);
            QEnterEvent event(point,widget.mapTo(widget.window(),point),widget.mapToGlobal(point));
            QApplication::sendEvent(&widget,&event);};
        for(bool dark:{false,true})for(auto material:{PixelPaint::ButtonMaterial::Glass,PixelPaint::ButtonMaterial::ClearGlass}){
            Theme::setDark(dark);QWidget host;QVBoxLayout layout(&host);
            QAction action("Create / upload");action.setCheckable(true);
            ActionButton button(&action,"plus",176,&host,ActionButton::Appearance::Primary);
            button.setMaterial(material);layout.addWidget(&button);
            SideNavigation navigation(&host);navigation.setCollapsed(true);
            navigation.setMaterial(material);layout.addWidget(&navigation);
            host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            auto *home=qobject_cast<QAbstractButton *>(navigation.findChild<QWidget *>("navigationPage0"));QVERIFY(home);
            QImage sheet(1040,230,QImage::Format_ARGB32_Premultiplied);sheet.fill(Theme::background);
            QPainter painter(&sheet);painter.setFont(Theme::font(13));painter.setPen(Theme::text);
            const QStringList labels={"Idle","Hover","Pressed","Selected","Disabled"};
            QSignalSpy triggered(&action,&QAction::triggered),requested(&navigation,&SideNavigation::pageRequested);
            for(int mode=0;mode<5;++mode){
                action.setEnabled(mode!=4);action.setChecked(mode==3);button.clearFocus();
                navigation.setEnabled(mode!=4);navigation.setCurrentPage(mode==3?0:1);home->clearFocus();
                leave(button);leave(*home);
                if(mode==1||mode==2){enter(button);QVERIFY(PopupSurface::pointerOver(&button));}
                if(mode==2)QTest::mousePress(&button,Qt::LeftButton);
                const auto command=capture(button);
                if(mode==2)QTest::mouseRelease(&button,Qt::LeftButton);
                leave(button);
                if(mode==1||mode==2){enter(*home);QVERIFY(PopupSurface::pointerOver(home));}
                if(mode==2)QTest::mousePress(home,Qt::LeftButton);
                const auto page=capture(*home);
                if(mode==2)QTest::mouseRelease(home,Qt::LeftButton);
                const int x=12+mode*205;painter.drawText(x,24,labels[mode]);
                painter.drawImage(QRectF(x,40,command.width(),command.height()),command);
                painter.drawImage(QRectF(x,108,page.width(),page.height()),page);
                if(mode==0){
                    enter(button);QVERIFY(capture(button)!=command);leave(button);QCOMPARE(capture(button),command);
                    enter(*home);QVERIFY(capture(*home)!=page);leave(*home);QCOMPARE(capture(*home),page);
                    button.setPopupActive(true);QVERIFY(capture(button)!=command);button.setPopupActive(false);
                    QCOMPARE(capture(button),command);
                }
            }
            QCOMPARE(triggered.count(),1);QCOMPARE(requested.count(),1);
            QTest::mouseClick(&button,Qt::LeftButton);QTest::mouseClick(home,Qt::LeftButton);
            QCOMPARE(triggered.count(),1);QCOMPARE(requested.count(),1);
            action.setEnabled(true);action.setChecked(false);navigation.setEnabled(true);navigation.setCurrentPage(1);
            QTest::keyClick(&button,Qt::Key_Space);QCOMPARE(triggered.count(),2);QVERIFY(action.isChecked());
            QTest::keyClick(home,Qt::Key_Space);QCOMPARE(requested.count(),2);QCOMPARE(navigation.currentPage(),0);
            leave(button);home->setFocus(Qt::OtherFocusReason);host.setAttribute(Qt::WA_KeyboardFocusChange,false);
            QVERIFY(!button.hasFocus());const auto unfocused=capture(button);
            button.setFocus(Qt::TabFocusReason);host.setAttribute(Qt::WA_KeyboardFocusChange);
            QVERIFY(button.hasFocus());QVERIFY(host.testAttribute(Qt::WA_KeyboardFocusChange));
            QVERIFY(capture(button)!=unfocused);
            painter.end();const QString output=qEnvironmentVariable("CRF_GLASS_PREVIEW_DIR");
            if(!output.isEmpty()){QVERIFY(QDir().mkpath(output));
                const QString prefix=material==PixelPaint::ButtonMaterial::ClearGlass?"/clear-controls":"/controls";
                QVERIFY(sheet.save(output+prefix+(dark?"-night.png":"-day.png")));}
        }
    }
    void realHostLifecycleAndPreview(){
        const bool previousDark=Theme::dark;const int previousScale=Theme::scalePercent();
        const auto restore=qScopeGuard([&]{Theme::setDark(previousDark);Theme::setScalePercent(previousScale);});
        ProcessStatsBackend stats;
        qInfo()<<"before host memory MB"<<stats.sample(false,true,false).value("memoryDetails");
        for(bool dark:{false,true}){
            Theme::setDark(dark);Theme::setScalePercent(100);
            TemplateWindow window(nullptr,nullptr,nullptr,TemplateWindow::FilesSource::Samples);window.showSavedState();QVERIFY(QTest::qWaitForWindowExposed(&window));
            window.showPage(0);QCoreApplication::processEvents();
            const auto objects=window.findChildren<QObject *>().size();
            auto *button=dynamic_cast<ActionButton *>(window.findChild<QWidget *>("createActionButton"));
            QVERIFY(button);QCOMPARE(button->material(),PixelPaint::ButtonMaterial::Flat);
            qInfo()<<"stable host objects"<<objects<<"memory MB"<<stats.sample(false,true,false).value("memoryDetails");
            auto *navigation=window.findChild<SideNavigation *>();QVERIFY(navigation);
            const auto defaultNavigation=navigation->grab().toImage();
            navigation->setMaterial(PixelPaint::ButtonMaterial::Flat);
            QCOMPARE(navigation->grab().toImage(),defaultNavigation);
            const QString flatOutput=qEnvironmentVariable("CRF_GLASS_PREVIEW_DIR");
            if(!flatOutput.isEmpty()){
                QVERIFY(QDir().mkpath(flatOutput));
                QVERIFY(window.grab().save(flatOutput+(dark?"/flat-night.png":"/flat-day.png")));
            }
            button->setMaterial(PixelPaint::ButtonMaterial::Glass);
            navigation->setMaterial(PixelPaint::ButtonMaterial::Glass);
            qreal peak=0;
            for(int i=0;i<12;++i){
                Theme::setScalePercent(i%2?100:125);
                const auto material=i%2?PixelPaint::ButtonMaterial::ClearGlass:PixelPaint::ButtonMaterial::Glass;
                button->setMaterial(material);navigation->setMaterial(material);
                navigation->setCurrentPage(i%3);button->setDown(i%2);button->setDown(false);
                QCoreApplication::processEvents();
                peak=qMax(peak,stats.sample(false,true,false).value("memoryOwn").toDouble());
            }
            navigation->setCurrentPage(0);Theme::setScalePercent(100);
            button->setMaterial(PixelPaint::ButtonMaterial::Glass);navigation->setMaterial(PixelPaint::ButtonMaterial::Glass);
            QCoreApplication::processEvents();QCOMPARE(window.findChildren<QObject *>().size(),objects);
            qInfo()<<"operation peak own MB"<<peak<<"settled objects"<<objects;
            const QString output=qEnvironmentVariable("CRF_GLASS_PREVIEW_DIR");
            if(!output.isEmpty()){
                QVERIFY(QDir().mkpath(output));
                QVERIFY(window.grab().save(output+(dark?"/glass-night.png":"/glass-day.png")));
                for(auto pair:{qMakePair(static_cast<QWidget *>(button),QString("create")),
                               qMakePair(navigation->findChild<QWidget *>("navigationPage0"),QString("home"))}){
                    QVERIFY(pair.first);QImage detail(pair.first->size()*3,QImage::Format_ARGB32_Premultiplied);
                    detail.setDevicePixelRatio(3);detail.fill(Qt::transparent);pair.first->render(&detail);
                    QVERIFY(detail.save(output+"/"+pair.second+(dark?"-night.png":"-day.png")));
                }
                button->setMaterial(PixelPaint::ButtonMaterial::ClearGlass);
                navigation->setMaterial(PixelPaint::ButtonMaterial::ClearGlass);
                QVERIFY(window.grab().save(output+(dark?"/clear-night.png":"/clear-day.png")));
            }
        }
        QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        qInfo()<<"after host memory MB"<<stats.sample(false,true,false).value("memoryDetails");
    }
    void paintCostAndNoRetainedObjects(){
        const auto count=qApp->findChildren<QObject *>().size();
        const int budget=QPixmapCache::cacheLimit();
        for(auto material:{PixelPaint::ButtonMaterial::Glass,PixelPaint::ButtonMaterial::ClearGlass})for(qreal dpr:{1.,1.5,2.}){
            QImage image(QSize(qRound(180*dpr),qRound(44*dpr)),QImage::Format_ARGB32_Premultiplied);
            image.setDevicePixelRatio(dpr);image.fill(Qt::transparent);QPainter p(&image);
            QElapsedTimer timer;timer.start();
            for(int i=0;i<2000;++i)PixelPaint::glassButton(p,QRectF(2,2,176,40),6,Theme::accent,
                {true,bool(i%2),bool(i%3==0),bool(i%5==0),true},material);
            qInfo()<<"glass material"<<int(material)<<"paint us, DPR"<<dpr<<":"<<timer.nsecsElapsed()/2000000.;
        }
        QCOMPARE(qApp->findChildren<QObject *>().size(),count);
        QCOMPARE(QPixmapCache::cacheLimit(),budget);
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(GlassButtonTest)
#include "glass_button_test.moc"
