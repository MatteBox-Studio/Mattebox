#pragma once
#include <QObject>
#include <QPointer>
class QWidget;
class AppMenu;

class ColorPalettePopup final : public QObject {
public:
    enum class Persistence { Commit, PreviewOnly };
    explicit ColorPalettePopup(QObject *parent=nullptr,Persistence persistence=Persistence::Commit);
    ~ColorPalettePopup() override;
    void toggleNear(QWidget *anchor);
private:
    QPointer<AppMenu> m_menu;
    Persistence m_persistence;
};
