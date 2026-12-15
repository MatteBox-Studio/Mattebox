#include <QtTest>
#include <QApplication>
#include <QContextMenuEvent>
#include <QLineEdit>
#include <QScrollArea>
#include <QLabel>
#include <QVBoxLayout>
#include <QPainter>
#include <QDir>
#include <QtMath>
#include <QSettings>
#include <QTimer>
#include <QScopeGuard>
#include <QSlider>
#include <QStyleOptionSlider>
#include "runtime/runtime_paths.h"
#include "ui/theme/theme.h"
#include "ui/theme/theme_appearance.h"
#include "ui/controls/action_button.h"
#include "ui/controls/surface.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/color_palette_popup.h"
#include "ui/controls/color_wheel.h"
#include "ui/pages/component_library_page.h"

class PalettePresetTests final : public QObject {
    Q_OBJECT
private slots:
    void palettePresetsKeepIndependentOrderedSlots();
    void embeddedFormBlankDoesNotDismissMenu();
    void componentLibraryShowsCompletePaletteWithoutSaving();
    void circularSwatchOutlineAntialiasesAcrossScales();
    void cardBrightnessKeepsPaletteGeometryAndDayIndependent();
    void dayCardHeadLosesTintWithoutGainingLightness();
};

#include "helpers/palette_presets_probe.h"
#include "helpers/menu_form_blank_probe.h"
void PalettePresetTests::dayCardHeadLosesTintWithoutGainingLightness(){
    auto *owner=ThemeAppearance::instance();
    const bool night=Theme::dark;
    const auto oldColor=owner->primary(false);
    const qreal oldBrightness=owner->brightness(false);
    Theme::setDark(false);
    const auto restore=qScopeGuard([&]{owner->cancel(oldColor,oldBrightness);Theme::setDark(night);});
    for(const QColor accent:{QColor("#0066ff"),QColor("#499852"),QColor("#be4610")}){
        for(qreal brightness:{-2.,-1.,-.5,0.}){
            owner->preview(accent,brightness);owner->flushPreview();
            const qreal amount=qAbs(brightness);
            const auto neutral=QColor::fromRgbF(1.-(10./255.)*amount,1.-(10./255.)*amount,1.-(8./255.)*amount);
            const qreal lightness=neutral.lightnessF()-(.015-.010*amount);
            const auto previous=QColor::fromHslF(accent.hslHueF(),accent.hsvSaturationF()*.45,lightness);
            const auto head=Theme::surfaceField.textureImage().pixelColor(0,0);
            QCOMPARE(head,Theme::surface);
            QVERIFY(qAbs(head.lightnessF()-previous.lightnessF())<=1./255.);
            const auto spread=[](QColor color){
                return qMax(color.red(),qMax(color.green(),color.blue()))-qMin(color.red(),qMin(color.green(),color.blue()));
            };
            const auto previousHead=QColor::fromRgb(previous.rgb());
            if(spread(previousHead)>=2)QVERIFY(spread(head)<spread(previousHead));
            QCOMPARE(head,QColor::fromRgb(QColor::fromHslF(accent.hslHueF(),accent.hsvSaturationF()*.15,lightness).rgb()));
        }
    }
}
void PalettePresetTests::cardBrightnessKeepsPaletteGeometryAndDayIndependent(){
    auto *owner=ThemeAppearance::instance();const bool mode=Theme::dark;
    const auto color=owner->primary(true);const qreal brightness=owner->brightness(true),card=owner->cardBrightness();
    QWidget anchor;anchor.resize(320,100);anchor.show();QVERIFY(QTest::qWaitForWindowExposed(&anchor));
    QSize daySize;QPoint dayWheel,dayHex;
    for(bool night:{false,true}){
        Theme::setDark(night);ColorPalettePopup popup(nullptr,ColorPalettePopup::Persistence::PreviewOnly);popup.toggleNear(&anchor);
        QTRY_VERIFY(QApplication::activePopupWidget());auto *menu=QApplication::activePopupWidget();
        auto *panel=menu->findChild<QWidget *>("colorPalettePanel");auto *slider=menu->findChild<QSlider *>("paletteCardSlider");
        auto *wheel=menu->findChild<QWidget *>("paletteWheel");auto *hex=menu->findChild<QWidget *>("paletteHexInput");QVERIFY(panel&&slider&&wheel&&hex);
        QCOMPARE(slider->isVisible(),night);
        if(night){for(auto *control:menu->findChildren<QSlider *>()){
            QStyleOptionSlider option;option.initFrom(control);option.orientation=Qt::Horizontal;option.minimum=control->minimum();option.maximum=control->maximum();option.sliderPosition=control->sliderPosition();option.sliderValue=control->value();
            const auto handle=control->style()->subControlRect(QStyle::CC_Slider,&option,QStyle::SC_SliderHandle,control);
            const int before=control->value();QTest::mouseClick(control,Qt::LeftButton,Qt::NoModifier,handle.center());QCOMPARE(control->value(),before);
        }}
        if(night){const auto frame=panel->grab().toImage();const qreal ratio=frame.devicePixelRatio();int height=-1;
            for(const auto name:{"paletteValueSlider","paletteSurfaceSlider","paletteCardSlider"}){
                auto *control=panel->findChild<QSlider *>(name);QVERIFY(control);QStyleOptionSlider option;option.initFrom(control);option.orientation=Qt::Horizontal;option.minimum=control->minimum();option.maximum=control->maximum();option.sliderPosition=control->value();option.sliderValue=control->value();
                const QRect handle=control->style()->subControlRect(QStyle::CC_Slider,&option,QStyle::SC_SliderHandle,control);
                const QPoint p=control->mapTo(panel,QPoint(control->width()-25,handle.center().y()));const int x=qRound(p.x()*ratio);int rows=0;
                const auto target=Theme::sliderTrackColor();for(int y=qRound((p.y()-6)*ratio);y<=qRound((p.y()+6)*ratio);++y)if(y>=0&&y<frame.height()){const auto c=frame.pixelColor(x,y);if(qAbs(c.red()-target.red())<3&&qAbs(c.green()-target.green())<3&&qAbs(c.blue()-target.blue())<3)++rows;}
                QVERIFY(rows>0);if(height<0)height=rows;else QCOMPARE(rows,height);
            }
        }
        if(!night){daySize=panel->size();dayWheel=wheel->mapTo(panel,QPoint());dayHex=hex->mapTo(panel,QPoint());}
        else {QCOMPARE(panel->size(),daySize);QCOMPARE(wheel->mapTo(panel,QPoint()),dayWheel);QCOMPARE(hex->mapTo(panel,QPoint()),dayHex);
            slider->setValue(0);owner->flushPreview();
            const auto root=Theme::background,base=Theme::surface,input=Theme::inputFillColor(),edge=Theme::surfaceOutlineColor();
            slider->setValue(1000);owner->flushPreview();QCOMPARE(Theme::background,root);
            const int slotLift=Theme::inputFillColor().lightness()-input.lightness();
            QVERIFY(Theme::surfaceOutlineColor().lightness()>edge.lightness());
            QCOMPARE(Theme::surfaceOutlineColor().alpha(),255);
            QVERIFY(slotLift>0&&slotLift<Theme::surface.lightness()-base.lightness());}
        auto *reset=menu->findChild<QAction *>("resetPalette");QVERIFY(reset);reset->trigger();owner->flushPreview();
        QCOMPARE(owner->primary(night),ThemeAppearance::defaultPrimary(night));QCOMPARE(owner->brightness(night),ThemeAppearance::defaultBrightness(night));
        if(night){QCOMPARE(owner->cardBrightness(),ThemeAppearance::defaultCardBrightness());QCOMPARE(Theme::surfaceOutlineColor(),QColor(78,78,78));}
        menu->close();QTRY_VERIFY(!QApplication::activePopupWidget());
    }
    QCOMPARE(owner->cardBrightness(),card);owner->cancel(color,brightness,card);Theme::setDark(mode);
}
void PalettePresetTests::embeddedFormBlankDoesNotDismissMenu(){verifyEmbeddedFormBlankDoesNotDismissMenu();}
void PalettePresetTests::componentLibraryShowsCompletePaletteWithoutSaving(){
    const bool night=Theme::dark;
    const auto before=ThemeAppearance::instance()->colorPresets(night);
    ComponentLibraryPage library(nullptr,4);library.resize(900,700);library.show();
    QVERIFY(QTest::qWaitForWindowExposed(&library));
    ActionButton *entry=nullptr;
    for(auto *widget:library.findChildren<QWidget *>())if(widget->property("catalogVariant")=="palette-with-presets")
        entry=dynamic_cast<ActionButton *>(widget);
    QVERIFY(entry);QTest::mouseClick(entry,Qt::LeftButton);
    QTRY_VERIFY(QApplication::activePopupWidget());
    auto *menu=QApplication::activePopupWidget();
    QVERIFY(menu->findChild<ColorWheel *>("paletteWheel"));
    for(int i=1;i<=5;++i)QVERIFY(menu->findChild<QWidget *>(QString("palettePreset%1Button").arg(i)));
    auto *hex=menu->findChild<QLineEdit *>("paletteHexInput");
    auto *add=menu->findChild<QAction *>("palettePresetAdd");QVERIFY(hex&&add);
    hex->setText("#123456");emit hex->textEdited(hex->text());add->trigger();
    QCOMPARE(ThemeAppearance::instance()->colorPresets(night),before);
    menu->close();QTRY_VERIFY(!QApplication::activePopupWidget());
}
void PalettePresetTests::circularSwatchOutlineAntialiasesAcrossScales(){
    for(qreal ratio:{1.,1.25,1.5,2.}){
        QImage image(QSize(qCeil(32*ratio),qCeil(32*ratio)),QImage::Format_ARGB32_Premultiplied);
        image.setDevicePixelRatio(ratio);image.fill(Qt::transparent);
        {QPainter painter(&image);PixelPaint::circleSurface(painter,QRectF(2,2,28,28),Qt::transparent,Qt::black);}
        int soft=0,solid=0;
        for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x){
            const int alpha=qAlpha(image.pixel(x,y));soft+=alpha>0&&alpha<255;solid+=alpha==255;
        }
        QVERIFY2(soft>12,"Circular outline must retain antialiased edge coverage");
        QVERIFY2(soft>solid,"Circular outline must not collapse into a hard jagged mask");
    }
}
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(PalettePresetTests)
#include "palette_preset_test.moc"
