#pragma once
#include <QPlainTextEdit>

// The shared bounded, wrapping variant of inline text input.
class WrappedTextInput final : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit WrappedTextInput(QWidget *parent=nullptr);
    void setEditBounds(const QRect &bounds);
    void setMultiline(bool enabled){m_multiline=enabled;}
    bool isMultiline() const{return m_multiline;}
    void setReadOnlyText(const QString &text);
signals:
    void accepted();
    void cancelled();
protected:
    void focusInEvent(QFocusEvent *) override;
    void inputMethodEvent(QInputMethodEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
private:
    void fitHeight();
    QRect m_bounds;
    bool m_multiline=false;
};
