#pragma once
#include <QLabel>
#include "../theme/theme.h"
class PageTitle final : public QLabel {
public:
    enum Variant { Regular, Brand, Section };
    explicit PageTitle(const QString &text,QWidget *parent=nullptr,Variant variant=Regular):QLabel(text,parent) {
        setObjectName("pageTitle");setProperty("scaleManaged",true);
        setProperty("themeTextRole","brand");setWordWrap(true);
        const auto refresh=[this,variant]{
            setFont(variant==Brand
                        ?Theme::latinFont(Theme::brandFontPixels(),QFont::DemiBold)
                        :Theme::font(Theme::headingFontPixels(),QFont::DemiBold));setMinimumHeight(Theme::actionHeight());
            setContentsMargins(Theme::dp(4),0,0,0);
            auto colors=palette();colors.setColor(QPalette::WindowText,Theme::titleTextColor("brand"));setPalette(colors);
        };
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,refresh);refresh();
    }
};
