#pragma once
#include "surface.h"
class QVBoxLayout;
class DeveloperSettings final : public Surface {
public:
    explicit DeveloperSettings(QWidget *parent=nullptr);
private:
    void rebuild();
    QVBoxLayout *m_layout;
    bool m_pending=false;
    bool m_renderedUnlocked=false;
};
