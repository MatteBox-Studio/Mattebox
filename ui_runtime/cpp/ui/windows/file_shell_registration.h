#pragma once
#include <QObject>
#include <QPointer>
#include <QStringList>
class FileBrowser;
class QProcess;

// Optional Shell registration for a live file window. COM and native path
// binding belong exclusively to the disposable STA helper.
class FileShellRegistration final:public QObject {
public:
    explicit FileShellRegistration(FileBrowser *);
    ~FileShellRegistration()override;
    long cookie()const{return m_cookie;}
    quintptr windowHandle()const{return m_window;}
    static QStringList mergeSelection(QStringList current,const QStringList &paths,unsigned flags);
protected:
    bool eventFilter(QObject *,QEvent *)override;
private:
    void synchronize();
    void submit();
    void receive();
    void stop();
    FileBrowser *m_browser;
    QPointer<QProcess> m_process;
    QByteArray m_output;
    QString m_desired,m_sent;
    quintptr m_window=0;
    quint64 m_generation=0;
    long m_cookie=0;
    QList<long> m_cookies;
    QMetaObject::Connection m_directoryBinding;
    bool m_waiting=false;
};
