#pragma once
#include "text_input.h"
#include "../theme/theme.h"
#include <QSpinBox>
#include <QKeyEvent>
#include <QResizeEvent>

// Qt owns validation and numeric adjustment; TextInput owns text and caret policy.
class NumberInput final : public QSpinBox {
public:
    explicit NumberInput(QWidget *parent=nullptr):QSpinBox(parent) {
        setFrame(false);setButtonSymbols(QAbstractSpinBox::NoButtons);
        setPalette(Theme::palette(this));
        auto *input=new TextInput(this);setLineEdit(input);
        // QAbstractSpinBox resets both when adopting an editor. Keep the
        // shared TextInput surface and command owner instead of native chrome.
        input->setFrame(false);input->setContextMenuPolicy(Qt::DefaultContextMenu);
        setFocusPolicy(Qt::StrongFocus);
        setSizePolicy(QSizePolicy::Preferred,QSizePolicy::Fixed);
        const auto metrics=[this]{setFont(Theme::font(Theme::settingsFontPixels()));setMinimumHeight(Theme::actionHeight());};
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,metrics);metrics();
    }
    QSize sizeHint() const override {auto size=QSpinBox::sizeHint();size.setHeight(Theme::actionHeight());return size;}
    QSize minimumSizeHint() const override {auto size=QSpinBox::minimumSizeHint();size.setHeight(Theme::actionHeight());return size;}
protected:
    void keyPressEvent(QKeyEvent *event) override {
        if(static_cast<TextInput *>(lineEdit())->routeVerticalArrow(event,false))return;
        QSpinBox::keyPressEvent(event);
    }
    void resizeEvent(QResizeEvent *event) override {QSpinBox::resizeEvent(event);lineEdit()->setGeometry(rect());}
    void paintEvent(QPaintEvent *) override {}
};
