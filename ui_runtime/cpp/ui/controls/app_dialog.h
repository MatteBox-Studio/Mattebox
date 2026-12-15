#pragma once
#include <QWidget>
#include <QPointer>
#include <QStringList>
#include <functional>
class Surface;
class QLabel;
class TextInput;
class ActionButton;
class QScrollArea;
class TaskProgress;
class QFileDialog;
class QVBoxLayout;

class AppDialog final : public QWidget {
    Q_OBJECT
public:
    enum class FileSelection { OpenFile, OpenFiles, SaveFile, Directory };
    static QObject *selectPaths(QWidget *host,FileSelection mode,const QString &title,
                            const QString &initial,const QString &filter,
                            std::function<void(QStringList)> selected,bool confirmOverwrite=true,
                            bool reportCancellation=false);
    enum class TaskDismissal { Cancel, Continue, Transfer };
    void setTaskTransfer(std::function<void()> transfer){m_taskDismissal=TaskDismissal::Transfer;m_taskTransfer=std::move(transfer);}
    void clearTaskTransfer(){m_taskTransfer={};}
    static AppDialog *input(QWidget *host,const QString &title,const QString &label,
                            std::function<void(QString)> accepted,const QString &initial={});
    static AppDialog *message(QWidget *host,const QString &title,const QString &message);
    static AppDialog *fileImport(QWidget *host,const QString &title,const QString &message,
                                 const QStringList &suffixes,std::function<void(QString)> selected);
    static AppDialog *progress(QWidget *host,const QString &title,const QString &message,std::function<void()> cancelled,
                               TaskDismissal dismissal=TaskDismissal::Cancel);
    static void retireForChildWindow(QWidget *host);
    static AppDialog *content(QWidget *host,const QString &title,QWidget *content,
                              std::function<void()> accepted={});
    static AppDialog *form(QWidget *host,const QString &title,QWidget *content,const QString &primary,std::function<bool()> submitted);
    ActionButton *primaryButton()const{return m_accept;}
    ActionButton *addFooterCommand(const QString &label,std::function<void()> command,const QString &glyph={});
    // Shared compact owner for consecutive binary choices inside dialog forms.
    static QVBoxLayout *optionGroup();
    static AppDialog *password(QWidget *host,const QString &title,const QString &label,
                              std::function<void(QString)> submitted,std::function<void()> cancelled={});
    static AppDialog *confirm(QWidget *host,const QString &title,const QString &message,
                              std::function<void()> accepted,QWidget *retainedPopup=nullptr);
    static AppDialog *choice(QWidget *host, const QString &title, const QString &message,
                             const QString &primary, std::function<void()> accepted,
                             const QString &alternate, std::function<void()> alternated,bool cancellable=false);
    TextInput *editor() const{return m_input;}
    void accept();
    void finish(std::function<void()> completed);
    void setChildWindowHandoff(bool enabled=true){m_childWindowHandoff=enabled;}
    void setPending(bool pending);
    void setMessage(const QString &message);
    void setProgress(qint64 completed,qint64 total);
    void insertFooterWidget(QWidget *widget);
    void insertFooterLeadingWidget(QWidget *widget);
    void setAsyncCommit(std::function<void(std::function<void(bool)>)> commit){m_asyncCommit=std::move(commit);}
protected:
    bool eventFilter(QObject *,QEvent *) override;
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void closeEvent(QCloseEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dropEvent(QDropEvent *) override;
    bool focusNextPrevChild(bool next) override;
private:
    AppDialog(QWidget *,const QString &,const QString &,bool,bool,QWidget *content=nullptr,bool progress=false,QWidget *retainedPopup=nullptr);
    void reposition();
    Surface *m_panel;
    QScrollArea *m_scroll;
    QWidget *m_content,*m_footer;
    QLabel *m_title,*m_message;
    TaskProgress *m_progress=nullptr;
    TextInput *m_input=nullptr;
    ActionButton *m_accept,*m_cancel=nullptr;
    QPointer<QWidget> m_previousFocus;
    QPointer<QWidget> m_retainedPopup;
    std::function<void(QString)> m_accepted;
    std::function<void(std::function<void(bool)>)> m_asyncCommit;
    std::function<void()> m_dismissed;
    std::function<void()> m_taskTransfer;
    std::function<bool()> m_submitted;
    QStringList m_fileSuffixes;
    std::function<void(QString)> m_fileSelected;
    bool m_passwordMode=false,m_pending=false,m_committing=false;
    bool m_handoff=false;
    bool m_childWindowHandoff=false,m_finishing=false;
    TaskDismissal m_taskDismissal=TaskDismissal::Cancel;
    bool m_explicitCancel=false;
    qreal m_scrimOpacity=1.;
};
