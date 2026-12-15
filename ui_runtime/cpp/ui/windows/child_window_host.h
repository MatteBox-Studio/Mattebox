#pragma once
#include <QObject>
#include <QPointer>
#include <QHash>
#include <QSet>
#include <QSize>
#include <functional>
class QWidget;
class FramelessWindow;

class ChildWindowHost final : public QObject {
    Q_OBJECT
public:
    static ChildWindowHost *forOwner(QWidget *owner);
    FramelessWindow *open(const QString &key,const QString &title,
        std::function<QWidget *()> createLayout,QSize preferred=QSize(720,560),
        QSize minimum=QSize(420,320),bool restoreAtLeastPreferred=false,bool *created=nullptr,const QString &geometryKey={},
        std::function<QWidget *()> createFooter={});
    ~ChildWindowHost() override;
    int windowCount() const{return m_windows.size();}
    QWidget *ownerWindow() const;
    FramelessWindow *find(const QString &key) const;
    bool closeChildren();
protected:
    bool eventFilter(QObject *,QEvent *) override;
private:
    explicit ChildWindowHost(QWidget *);
    QPointer<QWidget> m_owner;
    QHash<QString,QPointer<FramelessWindow>> m_windows;
    QSet<FramelessWindow *> m_all;
};
