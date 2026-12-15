#include "color_palette_popup.h"
#include "color_wheel.h"
#include "app_menu.h"
#include "action_button.h"
#include "app_toast.h"
#include "text_input.h"
#include "scale_slider.h"
#include "../theme/theme.h"
#include "../theme/theme_appearance.h"
#include <QApplication>
#include <QClipboard>
#include <QAction>
#include <QLabel>
#include <QVBoxLayout>
#include <QSignalBlocker>
#include <QWidgetAction>
#include <QScrollArea>
#include <QScreen>
#include <QRegularExpression>
#include <array>

namespace {
class PalettePanel final : public QWidget {
public:
    explicit PalettePanel(AppMenu *menu,bool previewOnly):QWidget(menu),m_owner(ThemeAppearance::instance()),m_menu(menu),m_previewOnly(previewOnly){
        setObjectName("colorPalettePanel");
        auto *layout=new QVBoxLayout(this);layout->setContentsMargins(Theme::dp(8),Theme::dp(8),Theme::dp(8),Theme::dp(8));
        layout->setSpacing(Theme::dp(Theme::controlSpacing));
        const auto label=[&](const char16_t *text,int pixels){
            auto *item=new QLabel(QString::fromUtf16(text),this);item->setFont(Theme::font(pixels));layout->addWidget(item);return item;
        };
        label(u"\u4e3b\u9898\u5916\u89c2",14);
        auto *paletteRow=new QHBoxLayout;
        paletteRow->setSpacing(Theme::dp(6));
        paletteRow->addStretch(1);
        m_wheel=new ColorWheel(this);paletteRow->addWidget(m_wheel,0,Qt::AlignVCenter);
        auto *presets=new QVBoxLayout;presets->setSpacing(Theme::dp(8));
        auto *add=new QAction(QString::fromUtf16(u"\u6dfb\u52a0\u5f53\u524d\u989c\u8272"),this);
        add->setObjectName("palettePresetAdd");
        m_add=new ActionButton(add,"plus",0,this,ActionButton::Appearance::Outline);
        m_add->setIconOnly(true);m_add->setCircular(true);m_add->setIdleGlyphOpacity(.6);presets->addWidget(m_add,0,Qt::AlignHCenter);
        for(int i=0;i<5;++i){
            auto *action=new QAction(this);action->setObjectName(QString("palettePreset%1").arg(i+1));
            auto *button=new ActionButton(action,{},0,this,ActionButton::Appearance::Outline);
            button->setIconOnly(true);button->setColorSwatch(QColor());button->setContextMenuPolicy(Qt::CustomContextMenu);
            m_presets[i]=button;presets->addWidget(button,0,Qt::AlignHCenter);
            connect(action,&QAction::triggered,this,[this,i]{
                const auto colors=currentPresets();const auto color=colors.value(i);
                if(!color.isValid())return;
                m_draft=false;applyHex(color.name(QColor::HexRgb));syncHex();
            });
            connect(button,&QWidget::customContextMenuRequested,this,[this,button,i](QPoint point){
                auto *menu=new AppMenu(m_menu);
                menu->setObjectName("palettePresetContextMenu");
                menu->setContentAnchor(button,[button]{return button->rect();});
                menu->setScreenAnchor([anchor=QPointer<QWidget>(button),point]{
                    return anchor?anchor->mapToGlobal(point):QPoint();
                });
                menu->setRetainParentOnCommand(true);
                auto *selected=menu->addAction(QString::fromUtf16(u"\u6e05\u7a7a\u9009\u4e2d"));
                auto *all=menu->addAction(QString::fromUtf16(u"\u6e05\u7a7a\u6240\u6709"));
                selected->setEnabled(currentPresets().value(i).isValid());
                connect(selected,&QAction::triggered,this,[this,i]{
                    auto colors=currentPresets();colors[i]=QColor();savePresets(colors);
                });
                connect(all,&QAction::triggered,this,[this]{
                    auto colors=currentPresets();for(auto &color:colors)color=QColor();savePresets(colors);
                });
                connect(menu,&QMenu::aboutToHide,menu,&QObject::deleteLater);
                menu->popup(button->mapToGlobal(point));
            });
        }
        presets->addStretch(1);paletteRow->addLayout(presets);
        // The wheel includes an internal transparent margin; balance the
        // visible disc against the right edge of the preset buttons.
        paletteRow->addSpacing(Theme::dp(16));paletteRow->addStretch(1);
        layout->addLayout(paletteRow);
        const auto resizePresets=[this]{
            m_add->setFixedSize(Theme::dp(32),Theme::dp(32));
            for(auto *button:m_presets)button->setFixedSize(Theme::dp(28),Theme::dp(28));
        };
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[resizePresets](int){resizePresets();});
        resizePresets();
        m_localPresets[0]=m_owner->colorPresets(false);m_localPresets[1]=m_owner->colorPresets(true);
        auto *brightnessBlock=new QWidget(this);m_brightnessLayout=new QVBoxLayout(brightnessBlock);m_brightnessLayout->setContentsMargins(0,0,0,0);
        m_brightnessLayout->setSpacing(layout->spacing());
        const auto brightnessLabel=[&](const char16_t *text){auto *caption=new QLabel(QString::fromUtf16(text),brightnessBlock);caption->setFont(Theme::font(Theme::auxiliaryFontPixels()));m_brightnessLayout->addWidget(caption);return caption;};
        auto *valueCaption=brightnessLabel(u"\u4e3b\u9898\u8272\u660e\u5ea6");
        m_value=new ScaleSlider(this,ScaleSlider::Purpose::Palette);m_value->setRange(350,1000);
        m_value->setObjectName("paletteValueSlider");m_brightnessLayout->addWidget(m_value);
        auto *surfaceCaption=brightnessLabel(u"\u754c\u9762\u660e\u6697");
        m_surface=new ScaleSlider(this,ScaleSlider::Purpose::Palette);
        m_surface->setObjectName("paletteSurfaceSlider");m_brightnessLayout->addWidget(m_surface);
        brightnessBlock->setFixedHeight(valueCaption->sizeHint().height()+surfaceCaption->sizeHint().height()+m_value->sizeHint().height()+m_surface->sizeHint().height()+3*layout->spacing());
        m_cardCaption=brightnessLabel(u"\u5361\u7247\u660e\u6697");
        m_card=new ScaleSlider(this,ScaleSlider::Purpose::Palette);m_card->setObjectName("paletteCardSlider");m_card->setRange(0,1000);m_card->setAccessibleName(m_cardCaption->text());m_brightnessLayout->addWidget(m_card);
        layout->addWidget(brightnessBlock);
        auto *row=new QHBoxLayout;row->setSpacing(Theme::dp(Theme::controlSpacing));
        auto *copy=new QAction(QString::fromUtf16(u"\u590d\u5236"),this);copy->setObjectName("copyPaletteColor");
        row->addWidget(new ActionButton(copy,{},56,this,ActionButton::Appearance::Primary));
        m_hex=new TextInput(this);m_hex->setObjectName("paletteHexInput");m_hex->setMaxLength(7);
        m_hex->setMinimumWidth(Theme::dp(60));m_hex->setAccessibleName(QString::fromUtf16(u"\u5341\u516d\u8fdb\u5236\u989c\u8272"));row->addWidget(m_hex,1);
        auto *reset=new QAction(QString::fromUtf16(u"\u91cd\u7f6e"),this);reset->setObjectName("resetPalette");
        row->addWidget(new ActionButton(reset,{},50,this,ActionButton::Appearance::Outline));
        auto *cancel=new QAction(QString::fromUtf16(u"\u53d6\u6d88"),this);cancel->setObjectName("cancelPalette");
        row->addWidget(new ActionButton(cancel,{},50,this,ActionButton::Appearance::Outline));layout->addLayout(row);
        resetFromMode();
        connect(m_wheel,&ColorWheel::picked,this,[this](qreal hue,qreal saturation){
            m_draft=false;
            m_color=QColor::fromHsvF(hue,saturation,m_value->value()/1000.);preview();syncHex();
        });
        connect(m_value,&QSlider::valueChanged,this,[this](int value){
            m_draft=false;
            m_color=QColor::fromHsvF(qMax(0.,m_color.hsvHueF()),m_color.hsvSaturationF(),value/1000.);preview();syncHex();
        });
        connect(m_surface,&QSlider::valueChanged,this,[this](int){preview();});
        connect(m_card,&QSlider::valueChanged,this,[this](int){preview();});
        connect(m_hex,&QLineEdit::textEdited,this,[this](const QString &text){m_draft=true;if(applyHex(text)){m_draft=false;syncHex();}});
        connect(m_hex,&QLineEdit::editingFinished,this,[this]{
            if(m_cancelled)return;
            applyHex(m_hex->text());m_draft=false;syncHex();
        });
        connect(copy,&QAction::triggered,this,[this]{
            QApplication::clipboard()->setText(m_color.name(QColor::HexRgb).toUpper());
            AppToast::show(this,QString::fromUtf16(u"\u5df2\u590d\u5236"),AppToast::Level::Success);
        });
        connect(add,&QAction::triggered,this,[this]{
            auto colors=currentPresets();const QColor current=QColor::fromRgb(m_color.rgb());
            for(const auto &color:colors)if(color.isValid()&&color.rgb()==current.rgb()){
                AppToast::show(this,QString::fromUtf16(u"\u9884\u8bbe\u5df2\u5b58\u5728"));return;
            }
            for(auto &color:colors)if(!color.isValid()){color=current;savePresets(colors);return;}
            AppToast::show(this,QString::fromUtf16(u"\u69fd\u4f4d\u5df2\u6ee1\uff0c\u53ef\u53f3\u952e\u5220\u9664"));
        });
        connect(cancel,&QAction::triggered,this,[this]{
            m_cancelled=true;m_owner->cancel(m_original,m_originalBrightness,m_originalCardBrightness);m_menu->close();
        });
        connect(reset,&QAction::triggered,this,[this]{
            m_draft=false;m_color=ThemeAppearance::defaultPrimary(m_night);
            const QSignalBlocker valueBlock(m_value),surfaceBlock(m_surface),cardBlock(m_card);
            m_value->setValue(qRound(m_color.valueF()*1000));
            m_surface->setValue(qRound(ThemeAppearance::defaultBrightness(m_night)*1000)+surfaceDisplayOffset());
            if(m_night)m_card->setValue(qRound(ThemeAppearance::defaultCardBrightness()*1000));
            preview();syncHex();
        });
        connect(m_owner,&ThemeAppearance::changed,this,[this]{if(m_night!=Theme::dark)resetFromMode();});
        connect(m_owner,&ThemeAppearance::colorPresetsChanged,this,[this](bool night){
            if(!m_previewOnly&&night==m_night)refreshPresets();
        });
    }
    void finish(){
        if(m_cancelled||m_finished)return;
        m_finished=true;m_owner->flushPreview();
        if(m_previewOnly){m_owner->cancel(m_original,m_originalBrightness,m_originalCardBrightness);return;}
        if(m_owner->primary(m_night).rgb()!=m_original.rgb() ||
            !qFuzzyCompare(1+m_owner->brightness(m_night),1+m_originalBrightness)||(m_night&&m_owner->cardBrightness()!=m_originalCardBrightness))m_owner->commit();
    }
private:
    int surfaceDisplayOffset() const { return m_night ? 0 : 1000; }
    QList<QColor> currentPresets() const {
        return m_previewOnly?m_localPresets[int(m_night)]:m_owner->colorPresets(m_night);
    }
    void savePresets(const QList<QColor> &colors){
        if(m_previewOnly){m_localPresets[int(m_night)]=colors;refreshPresets();}
        else m_owner->setColorPresets(m_night,colors);
    }
    void refreshPresets(){
        const auto colors=currentPresets();
        for(int i=0;i<5;++i){
            const auto color=colors.value(i);auto *button=m_presets[i];
            button->setColorSwatch(color);button->setProperty("presetColor",color);
            button->setAccessibleName(color.isValid()?color.name(QColor::HexRgb).toUpper():
                QString::fromUtf16(u"\u7a7a\u989c\u8272\u69fd"));
        }
    }
    void resetFromMode(){
        m_night=Theme::dark;m_color=m_original=m_owner->primary(m_night);
        m_originalBrightness=m_owner->brightness(m_night);m_draft=false;
        m_originalCardBrightness=m_owner->cardBrightness();
        {const QSignalBlocker block(m_card);m_card->setValue(qRound(m_originalCardBrightness*1000));}
        m_card->setVisible(m_night);m_cardCaption->setVisible(m_night);
        m_brightnessLayout->setSpacing(m_night?0:Theme::dp(Theme::controlSpacing));
        for(auto *slider:{m_value,m_surface,m_card}){slider->setMinimumHeight(m_night?Theme::dp(20):0);slider->setMaximumHeight(m_night?Theme::dp(20):QWIDGETSIZE_MAX);}
        const QSignalBlocker a(m_value),b(m_surface);
        m_value->setValue(qMax(350,qRound(m_color.valueF()*1000)));
        const int offset=surfaceDisplayOffset();
        m_surface->setRange(qRound(ThemeAppearance::minimumBrightness(m_night)*1000)+offset,
                            qRound(ThemeAppearance::maximumBrightness(m_night)*1000)+offset);
        m_surface->setValue(qRound(m_originalBrightness*1000)+offset);syncHex();m_wheel->setColor(m_color);refreshPresets();
    }
    void syncHex(){if(!m_draft)m_hex->setText(m_color.name(QColor::HexRgb).toUpper());m_wheel->setColor(m_color);}
    bool applyHex(QString text){
        text=text.trimmed().toUpper();if(!text.startsWith('#'))text.prepend('#');
        static const QRegularExpression format("^#[0-9A-F]{6}$");
        if(!format.match(text).hasMatch())return false;
        m_color=QColor(text);
        {const QSignalBlocker blocker(m_value);m_value->setValue(qMax(350,qRound(m_color.valueF()*1000)));}
        m_wheel->setColor(m_color);preview();return true;
    }
    void preview(){if(!m_cancelled)m_owner->preview(m_color,(m_surface->value()-surfaceDisplayOffset())/1000.,m_card->value()/1000.);}
    ThemeAppearance *m_owner;
    AppMenu *m_menu;
    ColorWheel *m_wheel=nullptr;
    ActionButton *m_add=nullptr;
    std::array<ActionButton *,5> m_presets{};
    QList<QColor> m_localPresets[2];
    ScaleSlider *m_value=nullptr,*m_surface=nullptr,*m_card=nullptr;
    QLabel *m_cardCaption=nullptr;QVBoxLayout *m_brightnessLayout=nullptr;
    TextInput *m_hex=nullptr;
    QColor m_color,m_original;
    qreal m_originalBrightness=0;
    qreal m_originalCardBrightness=0;
    bool m_night=false,m_draft=false,m_cancelled=false,m_finished=false;
    bool m_previewOnly=false;
};
}
ColorPalettePopup::ColorPalettePopup(QObject *parent,Persistence persistence):QObject(parent),m_persistence(persistence){}
ColorPalettePopup::~ColorPalettePopup(){if(m_menu)m_menu->close();}
void ColorPalettePopup::toggleNear(QWidget *anchor){
    if(m_menu){m_menu->close();return;}
    auto *menu=new AppMenu(anchor->window());menu->setObjectName("colorPalettePopup");menu->setToggleAnchor(anchor);
    auto *panel=new PalettePanel(menu,m_persistence==Persistence::PreviewOnly);
    auto *viewport=new QScrollArea(menu);viewport->setFrameShape(QFrame::NoFrame);viewport->setWidgetResizable(true);viewport->setWidget(panel);
    viewport->viewport()->setAutoFillBackground(false);
    panel->setAutoFillBackground(false);
    const auto area=anchor->screen()->availableGeometry();
    viewport->setFixedSize(qMin(Theme::dp(304),area.width()-Theme::dp(24)),
        qMin(panel->sizeHint().height(),area.height()-Theme::dp(32)));
    menu->addContentWidget(viewport);m_menu=menu;
    connect(menu,&QMenu::aboutToHide,this,[this,menu,panel]{panel->finish();m_menu.clear();menu->deleteLater();});
    menu->popup(anchor->mapToGlobal(QPoint(anchor->width()-menu->sizeHint().width()+2*AppMenu::shadowInset(),anchor->height()+Theme::dp(8))));
}
