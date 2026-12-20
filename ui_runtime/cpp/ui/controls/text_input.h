#pragma once
#include <QLineEdit>
#include <QPointer>
#include <functional>
class ActionButton;
class QAction;
class AppMenu;

class TextInput final : public QLineEdit {
public:
    explicit TextInput(QWidget *parent=nullptr);
    static QString maskedText(const QString &value,const QWidget *styleOwner);
    static QFont maskedDisplayFont(const QFont &source,qreal cellWidth,const QWidget *styleOwner);
    void setEchoMode(EchoMode mode);
    ActionButton *setTrailingAction(QAction *action, const QString &glyph);
    ActionButton *setClearAction(QAction *action);
    void acceptLocalFileDrops(std::function<void(const QString &)> receive);
    static void acceptLocalFileDrops(QWidget *target,std::function<void(const QStringList &)> receive);
    void setConsumeSubmitKeys(bool enabled=true){m_consumeSubmitKeys=enabled;}
    // Shared caret policy for wrapper controls whose native widget owns focus.
    bool routeVerticalArrow(QKeyEvent *event,bool deliverToEditorDuringComposition=true);
    void setContextMenuExtension(std::function<void(AppMenu *)> extension){m_contextMenuExtension=std::move(extension);}
    void setAdaptiveWidth(int minimum,int maximum);
    // 紧凑行（时间轴入/出点）：外高固定为 pixels 像素，文字上下留指定像素。
    void setCompactHeight(int pixels);
    void setCompactVerticalInset(int pixels);
    void setPlaceholderText(const QString &text);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
protected:
    void focusInEvent(QFocusEvent *) override;
    void inputMethodEvent(QInputMethodEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void hideEvent(QHideEvent *) override;
    void changeEvent(QEvent *) override;
private:
    void retireAccessory(ActionButton *&button);
    void refreshAccessory();
    void togglePassword();
    void refreshAdaptiveWidth();
    ActionButton *m_reveal=nullptr;
    QAction *m_revealAction=nullptr;
    ActionButton *m_trailing=nullptr;
    ActionButton *m_clear=nullptr;
    QPointer<QAction> m_clearAction;
    std::function<void(AppMenu *)> m_contextMenuExtension;
    EchoMode m_secretMode=Password;
    bool m_consumeSubmitKeys=false;
    int m_adaptiveMinimum=0,m_adaptiveMaximum=0;
    int m_compactHeight=0;
    int m_compactVerticalInset=-1;
};
