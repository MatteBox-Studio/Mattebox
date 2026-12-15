#pragma once
#include <QString>
#include <QColor>
#include <QImage>

// Process capability facts are separate from per-window DWM admission.
struct WindowShadowCapabilities {
    bool windows11=false;
    bool displayFallback=false;
    bool dwmComposition=false;
    bool assumeSystem=false;
    bool forceCustom=false;
    bool forceSystem=false;
    bool remoteSession=false;
    QString displays;
};
bool systemShadowCandidate(const WindowShadowCapabilities &facts);
bool useSystemWindowShadow(const WindowShadowCapabilities &facts);
WindowShadowCapabilities detectWindowShadowCapabilities();
const WindowShadowCapabilities &windowShadowCapabilities();
QColor compositeNativeBorderColor(const QColor &outline,const QColor &background);
QColor systemShadowContentColor(const QImage &field,const QColor &fallback);
