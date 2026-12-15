#pragma once
#include <QWidget>
class ResourceMonitor;

class TitleStatus final : public QWidget {
    Q_OBJECT
public:
    explicit TitleStatus(QWidget *parent=nullptr);
    ~TitleStatus() override;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    QString text() const{return m_text;}
protected:
    bool eventFilter(QObject *,QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void showEvent(QShowEvent *) override;
    void hideEvent(QHideEvent *) override;
private:
    void refresh();
    void updateActivity();
    ResourceMonitor *m_monitor;
    QString m_text;
};
