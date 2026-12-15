#pragma once
#include <QComboBox>
#include <QPointer>
class AppMenu;
class QPainter;
class OptionSelect final : public QComboBox {
public:
    explicit OptionSelect(QWidget *parent=nullptr);
    ~OptionSelect() override;
    QSize sizeHint() const override;
    void showPopup() override;
    void hidePopup() override;
    void setOnInteractiveRow(bool enabled){m_onInteractiveRow=enabled;update();}
    static void paintField(QPainter &painter,const QRectF &rect,const QString &text,bool hovered=false,bool focused=false,bool transparent=false);
protected:
    void paintEvent(QPaintEvent *) override;
    void hideEvent(QHideEvent *) override;
private:
    QPointer<AppMenu> m_menu;
    bool m_onInteractiveRow=false;
};
