#pragma once
#include <QString>
#include <QStringList>
#include <QList>
#include <functional>
#include <memory>

// Native Shell registration lives in its disposable STA host, never the UI.
// No Explorer hooks, window hiding or external application changes are used.
class FileShellWindowAdapter final {
public:
    using Selection=std::function<void(const QStringList &,unsigned)>;
    FileShellWindowAdapter(quintptr visibleWindow,Selection,std::function<void()> activate,quintptr alternateWindow=0);
    ~FileShellWindowAdapter();
    bool registerDirectory(const QString &directory);
    void revoke();
    long cookie()const;
    QList<long> cookies()const;
    QString error()const;
    static bool revokeCookie(long cookie);
private:
    class State;
    std::unique_ptr<State> m_state;
};
