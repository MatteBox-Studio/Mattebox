#pragma once
#include <QObject>
class BrowserHints final:public QObject {
    Q_OBJECT
public:
    enum class Kind { Toolbar,ViewTabs,MenuTabs,StarSearch,Preview };
    static constexpr int initialDelayMs=3000;
    static BrowserHints *instance();
    explicit BrowserHints(QObject *parent=nullptr,int delay=initialDelayMs);
    bool shouldShow(Kind kind=Kind::Toolbar)const;
    bool completed(Kind kind)const;
    bool complete(Kind kind=Kind::Toolbar);
signals:
    void changed();
private:
    bool m_ready=false;
};
