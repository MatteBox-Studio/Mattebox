#pragma once
#include "text_input.h"
#include "../theme/theme.h"
#include <QFontMetrics>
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
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,[this]{refreshMetrics();});
        refreshMetrics();
    }
    // 紧凑行（时间轴入/出点）：控件外高固定为 pixels 像素，文字上下留 verticalInset 像素。
    void setCompactMetrics(int pixels,int verticalInset){
        m_textInset=-1;
        m_compactHeight=qMax(0,pixels);
        m_verticalInset=qMax(0,verticalInset);
        refreshMetrics();
    }
    // 参数面板同一行的数值框：高度 = 字体行高 + 文字上下各 pixels 像素，
    // 字号不变；界面缩放变化时按新字号重算（setCompactMetrics 是给死高度，
    // 这个入口让高度跟字体走）。
    void setTextInsetMetrics(int pixels){
        m_textInset=pixels<0?-1:pixels;
        refreshMetrics();
    }
    QSize sizeHint() const override {auto size=QSpinBox::sizeHint();size.setHeight(rowHeight());return size;}
    QSize minimumSizeHint() const override {auto size=QSpinBox::minimumSizeHint();size.setHeight(rowHeight());return size;}
protected:
    void keyPressEvent(QKeyEvent *event) override {
        if(static_cast<TextInput *>(lineEdit())->routeVerticalArrow(event,false))return;
        QSpinBox::keyPressEvent(event);
    }
    void resizeEvent(QResizeEvent *event) override {QSpinBox::resizeEvent(event);lineEdit()->setGeometry(rect());}
    void paintEvent(QPaintEvent *) override {}
private:
    int rowHeight() const {return m_compactHeight>0?m_compactHeight:Theme::actionHeight();}
    void refreshMetrics(){
        setFont(Theme::font(Theme::settingsFontPixels()));
        if(m_textInset>=0){
            m_compactHeight=QFontMetrics(font()).height()+2*Theme::dp(m_textInset);
            m_verticalInset=Theme::dp(m_textInset);
        }
        if(m_compactHeight>0){
            setMinimumHeight(m_compactHeight);
            setMaximumHeight(m_compactHeight);
        }else{
            setMinimumHeight(Theme::actionHeight());
            setMaximumHeight(QWIDGETSIZE_MAX);
        }
        if(auto *input=static_cast<TextInput *>(lineEdit())){
            input->setCompactHeight(m_compactHeight);
            input->setCompactVerticalInset(m_verticalInset);
        }
        updateGeometry();
    }
    int m_compactHeight=0;
    int m_verticalInset=-1;
    int m_textInset=-1;
};
