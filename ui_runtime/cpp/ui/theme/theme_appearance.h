#pragma once
#include <QColor>
#include <QObject>
#include <QImage>
#include <array>
#include <limits>

class ThemeAppearance final : public QObject {
    Q_OBJECT
public:
    static ThemeAppearance *instance();
    static constexpr qreal defaultBrightness(bool night){return night?-.4:-1.2;}
    static constexpr qreal defaultCardBrightness(){return .10;}
    static constexpr qreal nightCardMaximumLift=18;
    // Source-only switch: true fades the neutral card layer over the shared
    // background, false preserves the established uniform translucent card.
    static constexpr bool nightCardGradient=true;
    static constexpr qreal minimumBrightness(bool night){return night?-1.:-2.;}
    static constexpr qreal maximumBrightness(bool night){return night?1.:0.;}
    static QColor defaultPrimary(bool night){return QColor(night?"#2488B2":"#106EBE");}
    QColor primary(bool night) const;
    QList<QColor> colorPresets(bool night) const;
    void setColorPresets(bool night,const QList<QColor> &colors);
    qreal brightness(bool night) const;
    qreal cardBrightness() const{return m_cardBrightness;}
    QColor nightInputBase() const{return m_nightInputBase;}
    bool colorButtonVisible() const;
    void initialize();
    void preview(const QColor &,qreal brightness,qreal cardBrightness=std::numeric_limits<qreal>::quiet_NaN());
    void flushPreview();
    void commit();
    void cancel(const QColor &,qreal brightness,qreal cardBrightness=std::numeric_limits<qreal>::quiet_NaN());
    void setColorButtonVisible(bool visible);
    void applyColors();
    void beginTransition();
    void setTransitionProgress(qreal progress);
    void endTransition();
    bool transitionActive()const{return m_transitionActive;}
    const QImage &preciseBackground(bool forSurface=false) const{
        if(forSurface&&!m_preciseCardUnderlay.isNull())return m_preciseCardUnderlay;
        return m_preciseBackground;
    }
    const QImage &preciseSurface(bool horizontal=false) const{return horizontal?m_preciseHorizontal:m_preciseSurface;}
signals:
    void changed();
    void transitionStarted();
    void transitionProgress(qreal progress);
    void transitionFinished();
    void colorButtonVisibilityChanged(bool);
    void colorPresetsChanged(bool night);
protected:
    bool event(QEvent *) override;
private:
    explicit ThemeAppearance(QObject *);
    QColor m_primary[2]={defaultPrimary(false),defaultPrimary(true)};
    qreal m_brightness[2]={defaultBrightness(false),defaultBrightness(true)};
    QColor m_pendingPrimary;
    QColor m_nightInputBase;
    qreal m_pendingBrightness=0;
    qreal m_cardBrightness=defaultCardBrightness(),m_pendingCardBrightness=defaultCardBrightness();
    QImage m_backgroundImage;
    QImage m_surfaceImage;
    QImage m_surfaceHorizontalImage;
    QImage m_preciseBackground,m_preciseSurface,m_preciseHorizontal,m_preciseCardUnderlay;
    std::array<QRgb,3> m_backgroundKey{};
    std::array<QRgb,5> m_surfaceKey{};
    bool m_surfaceNight=false;
    bool m_pending=false,m_posted=false,m_visible=true,m_transitionActive=false;
};
