#include "archive_files_page.h"
#include "runtime/file_operations.h"
#include "runtime/runtime_paths.h"
#include "../controls/check_box.h"
#include "../controls/app_dialog.h"
#include "../controls/app_menu.h"
#include "../controls/app_toast.h"
#include "../controls/action_button.h"
#include "../controls/file_table.h"
#include "../controls/file_tree.h"
#include "../controls/file_browser.h"
#include "../controls/file_document_preview.h"
#include "../models/file_hierarchy.h"
#include "../controls/selectable_label.h"
#include "../controls/elided_label.h"
#include "../controls/text_input.h"
#include "../controls/option_select.h"
#include "../controls/wrap_layout.h"
#include "../controls/surface.h"
#include "../models/file_model.h"
#include "../delegates/file_delegate.h"
#include "../theme/theme.h"
#include "../theme/icons.h"
#include "../theme/localized_text.h"
#include "../windows/child_window_host.h"
#include "../controls/task_progress.h"
#include "../../windowing/frameless_window.h"
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QDirIterator>
#include <QThreadPool>
#include <QHeaderView>
#include <QPointer>
#include <QVBoxLayout>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSet>
#include <QLocale>
#include <QLabel>
#include <QTemporaryDir>
#include <QMimeData>
#include <QClipboard>
#include <QApplication>
#include <QDesktopServices>
#include <QUrl>
#include <memory>
#include <array>

namespace ArchiveFilesPage {
namespace {
QString label(const char16_t *s){return QString::fromUtf16(s);}
QString archiveError(const FileArchive::Result &failure){
    auto result=UiText::notification(failure.message,UiText::text("Archive operation could not be completed"));
    if(!failure.recoveryDirectory.isEmpty())result+='\n'+label(u"\u539f\u6587\u4ef6\u5907\u4efd\u4fdd\u7559\u5728\uff1a")+'\n'+(failure.recoveryDirectories.isEmpty()?failure.recoveryDirectory:failure.recoveryDirectories.join('\n'));
    return result;
}
class Entries final:public QAbstractItemModel,public FileDragSource {
public:
    Entries(QVector<FileArchive::Entry> entries,QObject *parent):QAbstractItemModel(parent),m_entries(std::move(entries)){
        setProperty("fileNameColumn",0);setProperty("fileReadOnly",true);setProperty("fileExportSupported",true);
        setProperty("fileFixedView",true);setProperty("fileTreeRowExpansionActions",true);rebuild();
    }
    std::function<void(const QStringList &,std::function<void(QMimeData *)>)> exporter;
    void prepareDragData(const QStringList &ids,std::function<void(QMimeData *)> done)override{if(exporter)exporter(ids,std::move(done));else done(nullptr);}
    const QVector<FileArchive::Entry> &entries()const{return m_entries;}
    void replace(QVector<FileArchive::Entry> entries){
        beginResetModel();m_entries=std::move(entries);m_children.clear();m_ids.clear();m_parents.clear();m_rows.clear();rebuild();endResetModel();
    }
private:
    void rebuild(){
        QSet<QString> names;for(const auto &entry:m_entries)names.insert(entry.path);
        const int count=m_entries.size();
        for(int i=0;i<count;++i){const auto path=m_entries[i].path;for(int slash=path.indexOf('/');slash>=0;slash=path.indexOf('/',slash+1)){
            const auto directory=path.left(slash);if(names.contains(directory))continue;
            names.insert(directory);FileArchive::Entry entry;entry.path=directory;entry.directory=true;m_entries.append(entry);
        }}
        for(int i=0;i<m_entries.size();++i){const auto path=m_entries[i].path;const int slash=path.lastIndexOf('/');m_children[slash<0?QString():path.left(slash)].append(i);}
        m_parents.resize(m_entries.size());m_rows.resize(m_entries.size());
        for(int i=0;i<m_entries.size();++i)m_ids.insert(m_entries[i].path,i);
        for(auto it=m_children.cbegin();it!=m_children.cend();++it)for(int row=0;row<it.value().size();++row){
            const int entry=it.value()[row];m_parents[entry]=m_ids.value(it.key(),-1);m_rows[entry]=row;
        }
    }
public:
    QModelIndex index(int row,int column,const QModelIndex &parent={})const override{
        if(row<0||column<0||column>=4||(parent.isValid()&&parent.column()))return {};
        const auto rows=m_children.value(parent.isValid()?m_entries[int(parent.internalId())-1].path:QString());
        return row<rows.size()?createIndex(row,column,quintptr(rows[row]+1)):QModelIndex();
    }
    QModelIndex parent(const QModelIndex &index)const override{
        if(!index.isValid())return {};const int parent=m_parents[int(index.internalId())-1];
        return parent<0?QModelIndex():createIndex(m_rows[parent],0,quintptr(parent+1));
    }
    int rowCount(const QModelIndex &parent={})const override{
        if(parent.isValid()&&parent.column())return 0;
        return m_children.value(parent.isValid()?m_entries[int(parent.internalId())-1].path:QString()).size();
    }
    QModelIndexList match(const QModelIndex &start,int role,const QVariant &value,int hits=1,Qt::MatchFlags flags=Qt::MatchStartsWith|Qt::MatchWrap)const override{
        if(role==FileModel::IdentityRole&&flags.testFlag(Qt::MatchRecursive)){
            const int entry=m_ids.value(value.toString(),-1);return entry<0?QModelIndexList():QModelIndexList{createIndex(m_rows[entry],start.column(),quintptr(entry+1))};
        }return QAbstractItemModel::match(start,role,value,hits,flags);
    }
    int columnCount(const QModelIndex & ={})const override{return 4;}
    QVariant headerData(int column,Qt::Orientation orientation,int role)const override{
        if(orientation!=Qt::Horizontal||column<0||column>=4)return {};
        const int kinds[]{FileModel::Name,FileModel::Size,-1,FileModel::Modified};
        if(role==FileModel::ColumnKindRole)return kinds[column];
        if(role==Qt::DisplayRole)return QStringList{UiText::text("Name"),UiText::text("File size"),UiText::text("Type"),UiText::text("Modified")}[column];
        return {};
    }
    QVariant data(const QModelIndex &index,int role)const override{
        if(!index.isValid()||!index.internalId()||index.internalId()>quintptr(m_entries.size()))return {};
        const auto &e=m_entries[int(index.internalId())-1];
        if(role==FileModel::ColumnKindRole)return headerData(index.column(),Qt::Horizontal,role);
        if(role==FileModel::FolderRole)return e.directory;
        if(role==FileModel::IdentityRole)return e.path;
        if(role==FileModel::BytesRole)return QVariant::fromValue(e.size);
        if(role==FileModel::ModifiedTimeRole)return e.modified;
        if(role==Qt::DisplayRole){
            if(index.column()==0)return e.path.section('/',-1);
            if(index.column()==1)return e.directory?QString():FileModel::formatSize(e.size);
            if(index.column()==2)return e.directory?UiText::text("Folder"):QFileInfo(e.path).suffix();
            if(index.column()==3)return e.modified.isValid()?e.modified.toString("yyyy-MM-dd HH:mm"):QString();
        }
        return {};
    }
    Qt::ItemFlags flags(const QModelIndex &index)const override{return index.isValid()?Qt::ItemIsEnabled|Qt::ItemIsSelectable|Qt::ItemIsDragEnabled:Qt::NoItemFlags;}
    Qt::DropActions supportedDragActions()const override{return Qt::CopyAction;}
private:QVector<FileArchive::Entry> m_entries;QHash<QString,QVector<int>> m_children;QHash<QString,int> m_ids;QVector<int> m_rows,m_parents;
};

bool compression(const FileArchive::Request &request){
    return request.operation==FileArchive::Operation::Create7z||request.operation==FileArchive::Operation::CreateZip;
}
QString compressionTitle(const QString &destination){
    return label(u"\u6b63\u5728\u538b\u7f29 %1").arg(QDir::toNativeSeparators(destination));
}
class CompressionProgress final : public Surface {
public:
    explicit CompressionProgress(const QString &destination)
        :Surface(Surface::Kind::Table){
        setObjectName("archiveCompressionProgress");
        auto *layout=ensureContentLayout();
        auto *path=new ElidedLabel(this,Qt::ElideMiddle);
        path->setText(QDir::toNativeSeparators(destination));
        layout->addWidget(path);
        QList<QLabel *> labels{path};
        auto *metrics=new QGridLayout;
        const QStringList captions{label(u"\u5df2\u7528\u65f6\u95f4"),label(u"\u5269\u4f59\u65f6\u95f4\uff08\u4f30\u7b97\uff09"),label(u"\u6587\u4ef6"),
            label(u"\u603b\u5927\u5c0f"),label(u"\u901f\u5ea6\uff08\u4f30\u7b97\uff09"),label(u"\u5df2\u5904\u7406\uff08\u4f30\u7b97\uff09"),
            label(u"\u538b\u7f29\u540e\u5927\u5c0f"),label(u"\u538b\u7f29\u7387\uff08\u4f30\u7b97\uff09")};
        for(int i=0;i<captions.size();++i){
            const int column=i<3?0:3;
            const int row=i<3?i:i-3;
            auto *caption=new QLabel(captions[i],this);
            metrics->addWidget(caption,row,column);
            m_values[i]=new ElidedLabel(this);
            m_values[i]->setText(QStringLiteral("--"));
            m_values[i]->setAlignment(Qt::AlignRight|Qt::AlignVCenter);
            metrics->addWidget(m_values[i],row,column+1);
            labels.append(caption);
            labels.append(m_values[i]);
        }
        metrics->setColumnStretch(1,1);
        metrics->setColumnStretch(4,1);
        layout->addLayout(metrics);
        layout->addStretch();
        m_item=new ElidedLabel(this,Qt::ElideMiddle);
        m_item->setObjectName("archiveProgressItem");
        layout->addWidget(m_item);
        labels.append(m_item);
        m_progress=new TaskProgress(this);
        layout->addWidget(m_progress);
        const auto refreshMetrics=[metrics,labels]{
            const auto font=Theme::font(Theme::settingsFontPixels());
            for(auto *label:labels)label->setFont(font);
            metrics->setHorizontalSpacing(Theme::dp(Theme::controlSpacing));
            metrics->setVerticalSpacing(Theme::dp(Theme::controlSpacing/2.));
            metrics->setColumnMinimumWidth(2,Theme::dp(Theme::controlSpacing*2));
        };
        connect(Theme::notifier(),&Theme::Notifier::scaleChanged,this,refreshMetrics);
        refreshMetrics();
    }
    void updateProgress(int percent,const ArchiveProcess::Progress &details){
        const auto duration=[](qint64 seconds){
            return QStringLiteral("%1:%2:%3").arg(seconds/3600,2,10,QChar('0'))
                .arg(seconds/60%60,2,10,QChar('0')).arg(seconds%60,2,10,QChar('0'));
        };
        const auto size=[](qint64 bytes){return bytes<0?QStringLiteral("--"):FileModel::formatSize(bytes);};
        const double seconds=details.activeMilliseconds/1000.;
        const qint64 processed=details.percent>=0&&details.inputBytes>=0
            ?qint64(details.inputBytes*(details.percent/100.)):-1;
        const double speed=seconds>0&&processed>0?processed/seconds:0.;
        const auto files=details.files>=0?QLocale().toString(details.files):QStringLiteral("--");
        const auto completedFiles=details.filesProcessed>=0?QLocale().toString(details.filesProcessed):QStringLiteral("--");
        const QStringList values{duration(details.activeMilliseconds/1000),
            speed>0.?duration(qint64((details.inputBytes-processed)/speed)):QStringLiteral("--"),
            completedFiles+QStringLiteral(" / ")+files,size(details.inputBytes),
            speed>0.?size(qint64(speed))+QStringLiteral("/s"):QStringLiteral("--"),size(processed),size(details.outputBytes),
            processed>0&&details.outputBytes>=0?QLocale().toString(100.*details.outputBytes/processed,'f',1)+QLatin1Char('%'):QStringLiteral("--")};
        for(int i=0;i<values.size();++i)m_values[i]->setText(values[i]);
        if(percent>=95&&percent<100)m_item->setText(label(u"\u6b63\u5728\u6821\u9a8c\u548c\u4fdd\u5b58\u2026"));
        else if(details.paused)m_item->setText(label(u"\u5df2\u6682\u505c"));
        else m_item->setText(details.item.isEmpty()?label(u"\u51c6\u5907\u538b\u7f29\u2026"):details.item);
        m_progress->setProgress(percent,100);
    }
private:
    std::array<ElidedLabel *,8> m_values{};
    ElidedLabel *m_item=nullptr;
    TaskProgress *m_progress=nullptr;
};

class Operation final:public QObject {
public:
    using Reveal=std::function<void(const QString &)>;
    using Reset=std::function<void(QWidget *,Reveal)>;
    Operation(QWidget *host,FileArchive::Request request,std::function<void(const QString &)> reveal={},
              QString product={},Reset reset={})
        :QObject(product.isEmpty()?static_cast<QObject *>(compression(request)?host->window():host):qApp),
          m_host(host),m_ownerWindow(host->window()),m_request(std::move(request)),m_reveal(std::move(reveal)),m_product(std::move(product)),m_reset(std::move(reset)){
        setObjectName("archiveOperation");
        m_operations=FileOperations::instance();
        connect(m_operations,&FileOperations::archiveProgress,this,[this](quint64 id,int percent){
            if(id!=m_job)return;
            m_percent=percent;
            updateProgress();
        });
        connect(m_operations,&FileOperations::archiveProgressDetails,this,[this](quint64 id,const ArchiveProcess::Progress &details){
            if(id!=m_job)return;
            m_details=details;
            if(m_pause)m_pause->setEnabled(!m_cancelled&&details.canPause);
            if(m_pause)m_pause->setText(details.paused?label(u"\u7ee7\u7eed"):label(u"\u6682\u505c"));
            updateProgress();
        });
        connect(m_operations,&FileOperations::archiveFinished,this,[this](quint64 id,const FileArchive::Result &result){
            if(id!=m_job)return;m_job=0;
            const bool dismissed=!compression(m_request)&&(!m_dialog||!m_dialog->isVisible());
            endDialog();
            if(!m_host&&compression(m_request))m_host=m_ownerWindow;
            if(!m_host||(dismissed&&m_product.isEmpty())){deleteLater();return;}
            if(result.status==FileArchive::Status::Cancelled){
                m_terminal=true;const auto reset=m_reset;const auto host=m_host;const auto reveal=m_reveal;deleteLater();if(reset&&host)reset(host,reveal);return;
            }
            if(result.status==FileArchive::Status::PasswordRequired||result.status==FileArchive::Status::WrongPassword){password(result.status==FileArchive::Status::WrongPassword);return;}
            if(result.status==FileArchive::Status::ConfirmOverwrite){
                const QPointer<Operation> owner(this);
                attach(AppDialog::confirm(m_host,UiText::text("Archive"),label(u"\u76ee\u6807\u5df2\u5b58\u5728\u540c\u540d\u6587\u4ef6\uff0c\u662f\u5426\u66ff\u6362\uff1f"),[owner]{if(owner){owner->m_request.overwrite=true;owner->start();}}));return;
            }
            if(result.status==FileArchive::Status::Success){
                if(m_reveal){m_terminal=true;AppToast::show(m_host,label(u"\u79bb\u7ebf\u5305\u5bfc\u51fa\u5b8c\u6210"),AppToast::Level::Success);m_reveal(m_request.destination);deleteLater();return;}
                if(m_request.operation!=FileArchive::Operation::Test){
                    const QPointer<QWidget> host=m_host;
                    const auto present=[host,skipped=result.skippedLinks.size(),details=result.skippedLinks.mid(0,8)]{
                        if(!host)return;
                        if(skipped)AppDialog::message(host,label(u"\u89e3\u538b\u5b8c\u6210"),
                            label(u"\u5176\u4f59\u6587\u4ef6\u5df2\u89e3\u538b\uff0c\u5df2\u8df3\u8fc7 %1 \u4e2a\u65e0\u6cd5\u8fd8\u539f\u7684\u94fe\u63a5\u3002").arg(skipped)+'\n'+details.join('\n'));
                        else AppToast::show(host,label(u"\u538b\u7f29\u5305\u64cd\u4f5c\u5b8c\u6210"),AppToast::Level::Success);
                    };
                    if(!m_resultPresenter||!m_resultPresenter(result.outputPaths,present))present();
                    deleteLater();return;
                }
                if(m_request.operation==FileArchive::Operation::Test){
                    const auto locale=QLocale();
                    const auto text=UiText::text("Archive integrity verified")+"\n\n"+
                        UiText::text("Files: %1").arg(locale.toString(qulonglong(result.files)))+'\n'+
                        UiText::text("Folders: %1").arg(locale.toString(qulonglong(result.folders)))+'\n'+
                        UiText::text("Original size: %1").arg(FileModel::formatSize(result.bytes))+'\n'+
                        UiText::text("Archive size: %1").arg(FileModel::formatSize(result.packedBytes));
                    auto *dialog=AppDialog::message(m_host,UiText::text("Archive test"),text);dialog->setProperty("archiveTestResult",true);
                }
            }else if(result.status!=FileArchive::Status::Cancelled){
                if(!m_product.isEmpty())AppToast::show(m_host,archiveError(result),AppToast::Level::Error);
                else AppDialog::message(m_host,UiText::text("Archive"),archiveError(result));
            }
            m_terminal=true;
            deleteLater();
        });
    }
    ~Operation()override{cancel();endDialog();m_request.password.detach();m_request.password.fill('\0');}
    static bool resumeOffline(QWidget *host,const QString &product,Reveal reveal){
        for(auto *object:qApp->children())if(auto *task=dynamic_cast<Operation *>(object);task&&!task->m_terminal&&task->m_product==product){
            task->m_host=host;task->m_ownerWindow=host->window();task->m_reveal=std::move(reveal);
            if(task->m_job)task->showProgress();else if(task->m_dialog){task->m_dialog->raise();task->m_dialog->setFocus();}
            return true;
        }
        return false;
    }
    void start(){
        endDialog();
        m_resultPresenter={};
        if(m_host&&!m_reveal&&m_product.isEmpty())if(auto *browser=m_host->findChild<FileBrowser *>())m_resultPresenter=browser->captureChangedItemsPresenter();
        m_job=m_operations?m_operations->archive(m_request,true):0;
        m_cancelled=false;m_percent=0;m_details={};
        if(m_pause){m_pause->setEnabled(false);m_pause->setText(label(u"\u6682\u505c"));}
        if(m_cancel)m_cancel->setEnabled(true);
        if(!m_job){m_terminal=true;AppToast::show(m_host,label(u"\u64cd\u4f5c\u961f\u5217\u5df2\u6ee1"),AppToast::Level::Error);deleteLater();return;}
        showProgress();
    }
private:
    void showProgress(){
        if(m_child){m_child->raise();m_child->activateWindow();return;}
        if(m_dialog&&m_dialog->isVisible()){m_dialog->raise();return;}
        const QPointer<Operation> owner(this);
        const bool creating=compression(m_request);
        attach(AppDialog::progress(m_host,UiText::text("Archive"),creating?compressionTitle(m_request.destination):label(u"\u6b63\u5728\u5904\u7406\u538b\u7f29\u5305\u2026"),[owner]{if(owner)owner->cancel();},
             m_product.isEmpty()?AppDialog::TaskDismissal::Cancel:AppDialog::TaskDismissal::Continue));
        if(!m_dialog)return;
        m_dialog->setProperty("archiveJob",QVariant::fromValue(m_job));
        if(creating){
            makePauseCommand();
            auto *pause=new ActionButton(m_pause,{},0,m_dialog,ActionButton::Appearance::Outline);
            m_dialog->insertFooterLeadingWidget(pause);
            m_dialog->setTaskTransfer([owner]{
                if(!owner)return;
                owner->m_transferring=true;
                QMetaObject::invokeMethod(owner,[owner]{if(owner)owner->showChildProgress();},Qt::QueuedConnection);
            });
        }
        updateProgress();
    }
    void makePauseCommand(){
        if(m_pause)return;
        m_pause=new QAction(label(u"\u6682\u505c"),this);
        m_pause->setObjectName("archivePause");
        m_pause->setEnabled(false);
        connect(m_pause,&QAction::triggered,this,[this]{
            if(m_operations&&m_operations->setArchivePaused(m_job,!m_details.paused))m_pause->setEnabled(false);
        });
    }
    void showChildProgress(){
        m_transferring=false;
        if(!m_job||m_cancelled)return;
        auto *host=ChildWindowHost::forOwner(m_ownerWindow);
        if(!host){cancel();return;}
        makePauseCommand();
        if(!m_cancel){
            m_cancel=new QAction(UiText::text("Cancel"),this);
            m_cancel->setObjectName("archiveCancel");
            connect(m_cancel,&QAction::triggered,this,&Operation::cancel);
        }
        m_child=host->open(QStringLiteral("archive-progress:%1").arg(m_job),compressionTitle(m_request.destination),[this]{
            auto *layout=new CompressionProgress(m_request.destination);
            m_childProgress=layout;
            return layout;
        },QSize(660,420),QSize(460,320),false,nullptr,QStringLiteral("archive-progress"),[this]{
            auto *footer=new QWidget;
            auto *buttons=new WrapLayout(footer,WrapLayout::Purpose::Commands);
            buttons->setAlignment(Qt::AlignRight);
            buttons->addWidget(new ActionButton(m_pause,{},0,footer,ActionButton::Appearance::Outline));
            buttons->addWidget(new ActionButton(m_cancel,{},0,footer,ActionButton::Appearance::Outline));
            return footer;
        });
        if(!m_child){cancel();return;}
        connect(m_child,&QObject::destroyed,this,[this]{if(m_job)cancel();});
        updateProgress();
    }
    void updateProgress(){
        if(m_dialog&&m_dialog->isVisible())m_dialog->setProgress(m_percent,100);
        if(m_childProgress)m_childProgress->updateProgress(m_percent,m_details);
    }
    void cancel(){
        if(!m_operations||!m_job||m_cancelled)return;
        m_cancelled=true;
        if(m_pause)m_pause->setEnabled(false);
        if(m_cancel)m_cancel->setEnabled(false);
        m_operations->cancelArchive(m_job);
    }
    void attach(AppDialog *dialog){
        m_dialog=dialog;if(!dialog)return;
        connect(dialog,&QObject::destroyed,this,[this,dialog]{
            if(m_dialog.data()!=dialog&&!m_dialog.isNull())return;
            if(m_job){if(m_product.isEmpty()&&!m_transferring&&!m_child)cancel();}else deleteLater();
        });
    }
    void endDialog(){
        if(m_child){disconnect(m_child,nullptr,this,nullptr);m_child->close();m_child.clear();m_childProgress.clear();}
        const auto dialog=m_dialog;
        m_dialog.clear();
        if(!dialog)return;
        // A progress overlay being replaced no longer owns cancellation or
        // retirement of the operation, even if Qt destroys it a turn later.
        disconnect(dialog,nullptr,this,nullptr);
        dialog->clearTaskTransfer();
        dialog->close();
    }
    void password(bool wrong){
        const QPointer<Operation> owner(this);
        attach(AppDialog::password(m_host,UiText::text("Archive"),wrong?label(u"\u5bc6\u7801\u9519\u8bef\uff0c\u8bf7\u91cd\u8bd5"):label(u"\u8bf7\u8f93\u5165\u538b\u7f29\u5305\u5bc6\u7801"),[owner](const QString &value){if(owner){owner->m_request.password=value.toUtf8();owner->start();}}));
    }
    QPointer<QWidget> m_host,m_ownerWindow;QPointer<AppDialog> m_dialog;
    QPointer<FramelessWindow> m_child;
    QPointer<CompressionProgress> m_childProgress;
    QAction *m_pause=nullptr,*m_cancel=nullptr;
    ArchiveProcess::Progress m_details;
    bool m_transferring=false;
    QPointer<FileOperations> m_operations;
    FileArchive::Request m_request;
    std::function<void(const QString &)> m_reveal;
    FileBrowser::ChangedItemsPresenter m_resultPresenter;
    QString m_product;Reset m_reset;
    quint64 m_job=0;int m_percent=0;bool m_cancelled=false,m_terminal=false;
};
void submit(QWidget *host,FileArchive::Request request){(new Operation(host,std::move(request)))->start();}
void extractTo(QWidget *host,const QStringList &paths,const QString &destination){
    if(destination.isEmpty())return;
    FileArchive::Request request;request.operation=FileArchive::Operation::Extract;request.sources=paths;request.destination=destination;submit(host,std::move(request));
}
void extractNamedImpl(QWidget *host,const QStringList &paths){
    FileArchive::Request request;request.operation=FileArchive::Operation::Extract;
    request.extractionLayout=FileArchive::ExtractionLayout::AlongsideEachArchive;request.sources=paths;submit(host,std::move(request));
}

void create(QWidget *host,const QStringList &paths,bool zip,bool dialog,
            const QString &offlineName={},std::function<void(const QString &)> reveal={}){
    const auto info=QFileInfo(paths.first());const auto suffix=zip?".zip":".7z";
    QString destination=info.absoluteDir().filePath((paths.size()==1?info.fileName():info.absoluteDir().dirName())+suffix);
    const bool offline=!offlineName.isEmpty();
    if(offline)destination=RuntimePaths::settings().value("offlineExport/path",QDir(RuntimePaths::applicationRoot()).filePath(offlineName+"-offline.7z")).toString();
    if(dialog){
        auto *body=new QWidget;body->setObjectName("archiveCreationForm");auto *form=new QFormLayout(body);form->setContentsMargins(0,0,0,0);
        form->setSpacing(Theme::dp(Theme::controlSpacing));form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
        auto *path=new TextInput(body);path->setObjectName("archiveOutputPath");path->setText(destination);
        auto *browse=new QAction(UiText::text("Browse"),body);path->setTrailingAction(browse,"folder");
        QObject::connect(browse,&QAction::triggered,body,[host,path,offline]{AppDialog::selectPaths(path,AppDialog::FileSelection::SaveFile,label(u"\u538b\u7f29\u5305\u8def\u5f84"),path->text(),UiText::text("7z archive (*.7z);;zip archive (*.zip)"),
            [path=QPointer<TextInput>(path),offline](const QStringList &chosen){if(path&&!chosen.isEmpty()){path->setText(chosen.first());if(offline)RuntimePaths::settings().setValue("offlineExport/path",chosen.first());}},false);});
        if(offline)QObject::connect(path,&QLineEdit::editingFinished,body,[path]{RuntimePaths::settings().setValue("offlineExport/path",path->text());});
        auto *format=new OptionSelect(body);format->setObjectName("archiveFormat");format->addItems({"7z","zip"});format->setCurrentIndex(zip?1:0);
        auto *compression=new OptionSelect(body);compression->setObjectName("archiveCompression");
        const int levels[]{0,1,3,5,7,9};
        const QStringList names{label(u"\u4ec5\u5b58\u50a8"),label(u"\u6781\u901f\u538b\u7f29"),label(u"\u5feb\u901f\u538b\u7f29"),label(u"\u6807\u51c6\u538b\u7f29"),label(u"\u6700\u5927\u538b\u7f29"),label(u"\u6781\u9650\u538b\u7f29")};
        for(int i=0;i<6;++i)compression->addItem(QString::number(levels[i])+" - "+names[i],levels[i]);compression->setCurrentIndex(3);
        auto *password=new TextInput(body);password->setObjectName("archivePassword");password->setEchoMode(QLineEdit::Password);password->setMaxLength(1024);
        auto *includeConfig=offline?new CheckBox(label(u"\u5305\u542b\u7528\u6237\u6570\u636e"),body):nullptr;
        auto *includeHistory=offline?new CheckBox(label(u"\u5305\u542b\u53ef\u56de\u9000\u5386\u53f2\u7248\u672c"),body):nullptr;
        if(includeConfig){
            includeConfig->setObjectName("offlineExportIncludeConfig");
            includeHistory->setObjectName("offlineExportIncludeHistory");
            auto *programSize=new QLabel(label(u"\u6b63\u5728\u7edf\u8ba1\u2026"),body);
            form->addRow(label(u"\u7a0b\u5e8f\u5927\u5c0f"),programSize);
            auto *options=AppDialog::optionGroup();
            options->addWidget(includeConfig);options->addWidget(includeHistory);form->addRow(options);
            compression->setCurrentIndex(qMax(0,compression->findData(RuntimePaths::settings().value("offlineExport/compression",9).toInt())));
            const auto config=QFileInfo(paths.first()).absoluteDir().filePath("config");
            const QStringList excluded{QDir(config).filePath("runtime/updates"),QDir(config).filePath("temp")};
            const auto cancelled=std::make_shared<std::atomic_bool>(false);
            QObject::connect(body,&QObject::destroyed,qApp,[cancelled]{cancelled->store(true);});
            const QPointer<QLabel> programLabel(programSize);
            const QPointer<CheckBox> configLabel(includeConfig);
            const QPointer<CheckBox> historyLabel(includeHistory);
            QThreadPool::globalInstance()->start([paths,config,excluded,cancelled,programLabel,configLabel,historyLabel]{
                const auto sizeOf=[&](const QString &entry,const QStringList &omitted){
                    const QFileInfo info(entry);
                    if(!info.isDir())return quint64(qMax(qint64(0),info.size()));
                    quint64 bytes=0;
                    QDirIterator files(entry,QDir::Files|QDir::Hidden|QDir::System|QDir::NoSymLinks,QDirIterator::Subdirectories);
                    while(!cancelled->load()&&files.hasNext()){
                        files.next();
                        if(!FileArchive::sourceExcluded(files.filePath(),omitted))bytes+=quint64(qMax(qint64(0),files.fileInfo().size()));
                    }
                    return bytes;
                };
                quint64 bytes=0;
                for(const auto &entry:paths)bytes+=sizeOf(entry,excluded);
                const auto configBytes=sizeOf(config,excluded);
                const auto historyBytes=sizeOf(QDir(config).filePath("runtime/updates/version-history"),{});
                if(cancelled->load())return;
                QMetaObject::invokeMethod(qApp,[programLabel,configLabel,historyLabel,bytes,configBytes,historyBytes]{
                    if(programLabel)programLabel->setText(FileModel::formatSize(bytes));
                    if(configLabel)configLabel->setText(label(u"\u5305\u542b\u7528\u6237\u6570\u636e")+" ("+FileModel::formatSize(configBytes)+')');
                    if(historyLabel)historyLabel->setText(label(u"\u5305\u542b\u53ef\u56de\u9000\u5386\u53f2\u7248\u672c")+" ("+FileModel::formatSize(historyBytes)+')');
                },Qt::QueuedConnection);
            });
        }
        form->addRow(label(u"\u8def\u5f84"),path);
        if(offline)format->hide();else form->addRow(label(u"\u683c\u5f0f"),format);
        form->addRow(label(u"\u538b\u7f29\u7b49\u7ea7"),compression);
        auto *volumeRow=new QWidget(body);
        auto *volumeLayout=new QHBoxLayout(volumeRow);volumeLayout->setContentsMargins(0,0,0,0);
        auto *volume=new TextInput(volumeRow);volume->setObjectName("archiveVolumeSize");
        volume->setPlaceholderText(label(u"\u7559\u7a7a\u4e0d\u5206\u5377"));
        volume->setValidator(new QRegularExpressionValidator(QRegularExpression("[0-9]{1,7}"),volume));
        volume->setInputMethodHints(Qt::ImhDigitsOnly);
        auto *unit=new OptionSelect(volumeRow);unit->setObjectName("archiveVolumeUnit");unit->addItems({"MB","GB"});
        volumeLayout->addWidget(volume,1);volumeLayout->addWidget(unit);
        if(offline)volumeRow->hide();
        else{
            form->addRow(label(u"\u5206\u5377\u5927\u5c0f"),volumeRow);
            const auto updateVolume=[form,volumeRow,format]{form->setRowVisible(volumeRow,format->currentIndex()==0);};
            QObject::connect(format,&QComboBox::currentIndexChanged,body,updateVolume);updateVolume();
        }
        form->addRow(label(u"\u5bc6\u7801"),password);
        QObject::connect(format,&QComboBox::currentIndexChanged,body,[path,format]{
            const auto info=QFileInfo(path->text());path->setText(info.absoluteDir().filePath(info.completeBaseName()+'.'+format->currentText()));
        });
        auto *dialog=AppDialog::form(host,label(offline?u"\u5bfc\u51fa\u79bb\u7ebf\u5305":u"\u6dfb\u52a0\u5230\u538b\u7f29\u5305"),body,UiText::text("OK"),
            [host,paths,path,format,compression,password,volume,unit,includeConfig,includeHistory,reveal,offlineName]{
            FileArchive::Request request;request.sources=paths;request.destination=path->text();request.operation=format->currentIndex()?FileArchive::Operation::CreateZip:FileArchive::Operation::Create7z;
            request.compression=compression->currentData().toInt();
            if(offlineName.isEmpty()&&request.operation==FileArchive::Operation::Create7z&&!volume->text().isEmpty()){
                const quint64 multiplier=quint64(1)<<(unit->currentIndex()==1?30:20);
                const auto size=volume->text().toULongLong();
                if(!volume->hasAcceptableInput()||!size||size>(quint64(1)<<40)/multiplier){
                    AppToast::show(volume,label(u"\u5206\u5377\u5927\u5c0f\u5fc5\u987b\u4e3a\u6b63\u6574\u6570\uff0c\u4e14\u4e0d\u8d85\u8fc7 1 TB"),AppToast::Level::Error);
                    volume->setFocus();return false;
                }
                request.volumeBytes=size*multiplier;
            }
            request.password=password->text().toUtf8();password->clear();
            if(includeConfig&&includeConfig->isChecked()){
                const auto config=QFileInfo(paths.first()).absoluteDir().filePath("config");
                if(QFileInfo(config).isDir())request.sources.append(config);
                request.excludedDirectories={QDir(config).filePath("runtime/updates"),QDir(config).filePath("temp")};
            }
            if(includeHistory&&includeHistory->isChecked()){
                const auto history=QFileInfo(paths.first()).absoluteDir().filePath("config/runtime/updates/version-history");
                if(QFileInfo(history).isDir()){
                    if(includeConfig->isChecked())request.additionalSources.append(history);
                    else request.sources.append(history);
                }
            }
            if(!offlineName.isEmpty()){
                auto settings=RuntimePaths::settings();settings.setValue("offlineExport/path",request.destination);settings.setValue("offlineExport/compression",request.compression);
            }
            const auto reset=[paths,offlineName](QWidget *owner,Operation::Reveal reveal){create(owner,paths,false,true,offlineName,std::move(reveal));};
            auto *operation=new Operation(host,std::move(request),reveal,offlineName,offlineName.isEmpty()?Operation::Reset{}:reset);
             operation->start();
            return true;
        });
        if(dialog&&!offline){
            auto *original=new QAction(label(u"\u539f\u72487z"),dialog);
            auto *button=new ActionButton(original,{},0,nullptr,ActionButton::Appearance::Outline);
            button->setObjectName("archiveOriginal7z");dialog->insertFooterLeadingWidget(button);
            const auto showOriginal=[button,format]{button->setVisible(format->currentIndex()==0);};
            QObject::connect(format,&QComboBox::currentIndexChanged,button,showOriginal);showOriginal();
            QObject::connect(original,&QAction::triggered,dialog,[dialog,paths,path]{
                if(FileArchive::openOriginalCompressionDialog(paths,path->text()))dialog->close();
                else AppToast::show(dialog,label(u"\u65e0\u6cd5\u6253\u5f00\u539f\u7248 7-Zip\uff0c\u8bf7\u786e\u8ba4\u5df2\u5b89\u88c5 Windows \u7248 7-Zip"),AppToast::Level::Error);
            });
        }
        return;
    }
    FileArchive::Request request;request.sources=paths;request.destination=destination;request.operation=zip?FileArchive::Operation::CreateZip:FileArchive::Operation::Create7z;submit(host,std::move(request));
}
class ArchiveExport final:public QObject {
public:
    QMimeData *promised(const QStringList &members){
        return FileDragSource::promise(this,{"text/uri-list"},[this,members](std::function<void(QMimeData *)> done){prepare(members,std::move(done));});
    }
    ArchiveExport(QWidget *host):QObject(host),m_host(host){
        connect(FileOperations::instance(),&FileOperations::archiveFinished,this,[this](quint64 id,const FileArchive::Result &result){
            if(id!=m_job)return;m_job=0;auto done=std::move(m_done);
            if(result.status==FileArchive::Status::Success){m_ready=true;if(done)done(payload());}
            else {m_directory.reset();m_members.clear();if(result.status!=FileArchive::Status::Cancelled)AppToast::show(m_host,archiveError(result),AppToast::Level::Error);if(done)done(nullptr);}
        });
    }
    ~ArchiveExport()override{if(m_job)FileOperations::instance()->cancelArchive(m_job);m_source.password.fill('\0');}
    void setSource(FileArchive::Request source){m_source=std::move(source);}
    void prepare(QStringList members,std::function<void(QMimeData *)> done){
        members.removeDuplicates();members.sort();if(members.isEmpty()){done(nullptr);return;}
        if(m_ready&&members==m_members){done(payload());return;}
        if(m_job){AppToast::show(m_host,label(u"\u6b63\u5728\u51c6\u5907\u6587\u4ef6\uff0c\u8bf7\u7a0d\u5019"));done(nullptr);return;}
        m_ready=false;m_members=members;m_directory=std::make_shared<QTemporaryDir>(QDir::tempPath()+"/crf-archive-export-XXXXXX");
        if(!m_directory->isValid()){done(nullptr);return;}
        auto request=m_source;request.operation=FileArchive::Operation::Extract;request.members=members;request.destination=m_directory->path();request.destinationLease=m_directory;
        m_done=std::move(done);m_job=FileOperations::instance()->archive(request);
        if(!m_job){auto complete=std::move(m_done);m_directory.reset();complete(nullptr);}
    }
private:
    QMimeData *payload()const{
        QList<QUrl> urls;
        const QSet<QString> selected(m_members.cbegin(),m_members.cend());
        for(const auto &member:m_members){
            bool covered=false;for(int slash=member.indexOf('/');slash>=0;slash=member.indexOf('/',slash+1))if(selected.contains(member.left(slash))){covered=true;break;}
            const auto path=m_directory->filePath(member);if(!covered&&QFileInfo::exists(path))urls.append(QUrl::fromLocalFile(path));
        }
        return urls.isEmpty()?nullptr:FileDragSource::files(urls,m_directory);
    }
    QPointer<QWidget> m_host;FileArchive::Request m_source;quint64 m_job=0;bool m_ready=false;
    QStringList m_members;std::shared_ptr<QTemporaryDir> m_directory;std::function<void(QMimeData *)> m_done;
};

class BrowserPage final:public Surface {
public:
    BrowserPage(const QString &path,const QString &format):Surface(Surface::Kind::Table){
            setObjectName("archiveFilesPage");auto *page=this;auto *layout=ensureContentLayout();m_request.sources={path};m_request.format=format;
            auto *model=new Entries({},page);m_model=model;model->setProperty("fileRootLabel",QFileInfo(path).fileName());
            auto *browser=FileBrowser::fromModel(model,page);auto *table=static_cast<FileTree *>(browser->activeView());
            m_table=table;m_browser=browser;m_export=new ArchiveExport(this);
            auto *preview=new FileDocumentPreview(browser,browser->footer(),[this](const QString &member,FileArchive::Request *request){
                const auto entries=FileArchive::selectedEntries(m_model->entries(),{member});if(!request||entries.size()!=1||entries.first().directory||entries.first().link)return false;
                *request=m_request;return true;
            });
            browser->footer()->layout()->addWidget(preview->footerSlot());
            model->exporter=[this](const QStringList &members,std::function<void(QMimeData *)> done){done(m_export->promised(members));};
            connect(browser,&FileBrowser::moreRequested,this,[this](QPoint point){contextMenu(point);});
            connect(browser,&FileBrowser::fileActivated,this,[this](const QString &member){m_export->prepare({member},[](QMimeData *data){std::unique_ptr<QMimeData> payload(data);if(data&&!data->urls().isEmpty())QDesktopServices::openUrl(data->urls().first());});});
            auto *copy=new QAction(this);copy->setObjectName("archiveCopySelection");copy->setShortcut(QKeySequence::Copy);copy->setShortcutContext(Qt::WidgetWithChildrenShortcut);addAction(copy);
            connect(copy,&QAction::triggered,this,[this]{copySelection();});
            auto *extract=new QAction(label(u"\u63d0\u53d6\u6587\u4ef6\u2026"),page);extract->setProperty("glyph","download");browser->addCommand(extract);
            m_extract=extract;extract->setEnabled(false);
            QObject::connect(extract,&QAction::triggered,page,[this]{extractSelection();});
            m_readPanel=new QWidget(table->viewport());m_readPanel->setSizePolicy(QSizePolicy::Minimum,QSizePolicy::Minimum);
            m_readPanel->setObjectName("archiveReadPanel");
            m_readPanel->setMinimumWidth(Theme::dp(260));
            auto *panelLayout=new QVBoxLayout(m_readPanel);panelLayout->setSizeConstraint(QLayout::SetMinimumSize);
            panelLayout->setContentsMargins(Theme::dp(1),Theme::dp(1),Theme::dp(1),Theme::dp(1));panelLayout->setSpacing(Theme::dp(Theme::controlSpacing));
            auto *overlayLayout=new QVBoxLayout(table->viewport());overlayLayout->setContentsMargins(Theme::dp(24),Theme::dp(24),Theme::dp(24),Theme::dp(24));overlayLayout->addStretch(2);overlayLayout->addWidget(m_readPanel,0,Qt::AlignHCenter);overlayLayout->addStretch(3);
            m_status=new SelectableLabel(m_readPanel);m_status->setObjectName("archiveReadStatus");m_status->setWordWrap(true);m_status->setAlignment(Qt::AlignCenter);panelLayout->addWidget(m_status);
            auto *passwordRow=new QHBoxLayout;passwordRow->setSpacing(Theme::dp(Theme::controlSpacing));panelLayout->addLayout(passwordRow);
            m_password=new TextInput(m_readPanel);m_password->setObjectName("archiveReadPassword");m_password->setEchoMode(QLineEdit::Password);m_password->setMaxLength(1024);m_password->setMinimumWidth(Theme::dp(260));passwordRow->addWidget(m_password,1);
            m_password->setPlaceholderText(label(u"\u8bf7\u8f93\u5165\u538b\u7f29\u5305\u5bc6\u7801"));m_password->setConsumeSubmitKeys();m_password->hide();
            auto *submit=new QAction(label(u"\u786e\u8ba4"),m_readPanel);auto *submitButton=new ActionButton(submit,"check",0,m_readPanel,ActionButton::Appearance::Primary);submitButton->setObjectName("archivePasswordConfirm");passwordRow->addWidget(submitButton);submitButton->hide();
            m_submit=submitButton;
            connect(submit,&QAction::triggered,this,[this]{start();});connect(m_password,&QLineEdit::returnPressed,this,[this]{start();});
            auto *retry=new QAction(label(u"\u91cd\u8bd5"),m_readPanel);retry->setObjectName("archiveReadRetryAction");
            m_retry=new ActionButton(retry,"refresh",0,m_readPanel);
            auto retryPolicy=m_retry->sizePolicy();retryPolicy.setRetainSizeWhenHidden(true);m_retry->setSizePolicy(retryPolicy);
            panelLayout->addWidget(m_retry,0,Qt::AlignHCenter);m_retry->hide();
            connect(retry,&QAction::triggered,this,[this]{start();});
            layout->addWidget(browser,1);
            connect(FileOperations::instance(),&FileOperations::archiveFinished,this,[this](quint64 id,const FileArchive::Result &result){
                if(id!=m_job)return;m_job=0;m_password->setEnabled(true);m_submit->setEnabled(true);
                if(result.status==FileArchive::Status::Success){m_model->replace(result.entries);m_export->setSource(m_request);delete m_readPanel;m_readPanel=nullptr;m_status=nullptr;m_password=nullptr;m_retry=nullptr;m_extract->setEnabled(true);return;}
                if(result.status==FileArchive::Status::PasswordRequired||result.status==FileArchive::Status::WrongPassword){
                    m_status->setText(label(result.status==FileArchive::Status::WrongPassword?u"\u5bc6\u7801\u9519\u8bef\uff0c\u8bf7\u91cd\u8bd5":u"\u8bf7\u8f93\u5165\u538b\u7f29\u5305\u5bc6\u7801"));
                    m_password->show();m_submit->show();m_password->setFocus();
                }else {m_status->setText(archiveError(result));m_retry->show();}
                settleReadPanel();
            });
            start();
    }
    ~BrowserPage()override{if(m_job)FileOperations::instance()->cancelArchive(m_job);m_request.password.fill('\0');}
private:
    void settleReadPanel(){
        if(!m_readPanel||!m_readPanel->layout())return;
        m_readPanel->layout()->invalidate();m_readPanel->layout()->activate();
        auto size=m_readPanel->layout()->sizeHint();size.setWidth(qMax(size.width(),Theme::dp(260)));
        m_readPanel->setMinimumSize(size);
    }
    void start(){
        if(m_job)return;m_request.password=m_password->text().toUtf8();m_password->clear();
        m_job=FileOperations::instance()->archive(m_request);
        m_status->setText(label(m_job?u"\u6b63\u5728\u8bfb\u53d6\u538b\u7f29\u5305\u2026":u"\u64cd\u4f5c\u961f\u5217\u5df2\u6ee1"));m_status->show();
        m_password->setEnabled(!m_job);m_submit->setEnabled(!m_job);m_retry->setVisible(!m_job);
    }
    void copySelection(){
        m_export->prepare(m_browser->selectedIds(),[owner=QPointer<QWidget>(this)](QMimeData *data){if(!data)return;QApplication::clipboard()->setMimeData(data);if(owner)AppToast::show(owner,label(u"\u5df2\u590d\u5236"),AppToast::Level::Success);});
    }
    void extractSelection(){
        auto request=m_request;request.operation=FileArchive::Operation::Extract;request.members=m_browser->selectedIds();
        AppDialog::selectPaths(this,AppDialog::FileSelection::Directory,label(u"\u63d0\u53d6\u5230"),QFileInfo(m_request.sources.first()).absolutePath(),{},
            [owner=QPointer<QWidget>(this),request=std::move(request)](const QStringList &chosen)mutable{if(owner&&!chosen.isEmpty()){request.destination=chosen.first();submit(owner,std::move(request));}});
    }
    void contextMenu(QPoint point){
        if(!m_extract->isEnabled())return;AppMenu menu(this);menu.setObjectName("archiveFileContextMenu");const auto selected=m_browser->selectedIds();
        auto *open=menu.addAction(label(u"\u6253\u5f00"));open->setObjectName("archiveOpenSelection");open->setEnabled(selected.size()==1);menu.presentCommand(open);
        connect(open,&QAction::triggered,this,[this,selected]{
            if(selected.size()!=1)return;
            const auto entries=FileArchive::selectedEntries(m_model->entries(),selected);
            if(!entries.isEmpty()&&entries.first().directory)m_browser->navigate(selected.first());else m_browser->fileActivated(selected.first());
        });
        auto *copy=menu.addAction(label(u"\u590d\u5236"));copy->setObjectName("archiveCopy");copy->setIcon(Icons::glyph("copy"));copy->setEnabled(!selected.isEmpty());menu.presentCommand(copy);
        connect(copy,&QAction::triggered,this,[this]{copySelection();});
        auto *extract=menu.addAction(label(u"\u63d0\u53d6\u6587\u4ef6\u2026"));extract->setObjectName("archiveExtractSelection");extract->setIcon(Icons::glyph("download"));menu.presentCommand(extract);connect(extract,&QAction::triggered,this,[this]{extractSelection();});
        auto *test=menu.addAction(label(u"\u6d4b\u8bd5\u538b\u7f29\u5305"));test->setObjectName("archiveTest");menu.presentCommand(test);
        connect(test,&QAction::triggered,this,[this]{auto request=m_request;request.operation=FileArchive::Operation::Test;submit(this,std::move(request));});
        menu.addSeparator();auto *all=menu.addAction(label(u"\u5168\u9009"));all->setObjectName("archiveSelectAll");menu.presentCommand(all);connect(all,&QAction::triggered,m_table,&QAbstractItemView::selectAll);
        auto *properties=menu.addAction(label(u"\u5c5e\u6027"));properties->setObjectName("archiveProperties");menu.presentCommand(properties);
        connect(properties,&QAction::triggered,this,[this,selected]{
            const auto entries=FileArchive::selectedEntries(m_model->entries(),selected);quint64 files=0,folders=0,bytes=0;
            for(const auto &entry:entries){if(entry.directory)++folders;else {++files;bytes+=entry.size;}}
            AppDialog::message(this,label(u"\u5c5e\u6027"),label(u"\u6587\u4ef6\u6570\uff1a%1\n\u6587\u4ef6\u5939\u6570\uff1a%2\n\u5927\u5c0f\uff1a%3").arg(files).arg(folders).arg(FileModel::formatSize(bytes)));
        });menu.exec(point);
    }
    FileArchive::Request m_request;quint64 m_job=0;Entries *m_model=nullptr;FileTree *m_table=nullptr;FileBrowser *m_browser=nullptr;ArchiveExport *m_export=nullptr;
    QWidget *m_readPanel=nullptr;SelectableLabel *m_status=nullptr;TextInput *m_password=nullptr;QAction *m_extract=nullptr;ActionButton *m_retry=nullptr,*m_submit=nullptr;
};
}
static QString portableLauncherName(const QString &product){
#ifdef Q_OS_WIN
    return product+".exe";
#else
    return product;
#endif
}
void exportOffline(QWidget *host,const QString &product,std::function<void(const QString &)> reveal){
    if(!host||Operation::resumeOffline(host,product,reveal))return;
    QDir root(RuntimePaths::applicationRoot());
    const auto launcherName=portableLauncherName(product);
    const auto usable=[&]{return QFileInfo(root.filePath(launcherName)).isFile()&&QFileInfo(root.filePath("runtime/update.manifest")).isFile()&&QFileInfo(root.filePath("runtime/update.signature")).isFile();};
    if(!usable()){
        AppDialog::selectPaths(host,AppDialog::FileSelection::Directory,
            label(u"\u9009\u62e9\u5df2\u89e3\u5305\u7684\u53d1\u884c\u7248\u76ee\u5f55"),root.filePath("dist"),{},
            [owner=QPointer<QWidget>(host),launcherName,product,reveal=std::move(reveal)](const QStringList &chosen)mutable{
                if(!owner||chosen.isEmpty())return;const QDir root(chosen.first());
                if(!QFileInfo(root.filePath(launcherName)).isFile()||!QFileInfo(root.filePath("runtime/update.manifest")).isFile()||!QFileInfo(root.filePath("runtime/update.signature")).isFile()){
                    AppDialog::message(owner,label(u"\u5bfc\u51fa\u79bb\u7ebf\u5305"),label(u"\u76ee\u5f55\u7f3a\u5c11\u53d1\u884c\u7248\u542f\u52a8\u5668\u6216\u7b7e\u540d\u6e05\u5355"));return;}
                create(owner,{root.filePath(launcherName),root.filePath("runtime")},false,true,product,std::move(reveal));
            });return;
    }
    create(host,{root.filePath(launcherName),root.filePath("runtime")},false,true,product,std::move(reveal));
}
void extractNamed(QWidget *host,const QStringList &paths){
    if(!host||paths.isEmpty())return;
    for(const auto &path:paths)if(!FileArchive::readableName(path))return;
    extractNamedImpl(host,paths);
}
void open(QWidget *host,const QString &path,const QString &format){
    if(!host)return;
    ChildWindowHost::forOwner(host)->open("archive:"+path+':'+format,QFileInfo(path).fileName(),[path,format]{return new BrowserPage(path,format);});
}
void addCommands(AppMenu *menu,QWidget *host,const QStringList &paths,const QSet<QString> &directories){
    auto *archive=menu->addSubMenu("7-Zip");archive->setObjectName("archiveContextMenu");archive->menuAction()->setEnabled(!paths.isEmpty());
    archive->menuAction()->setIcon(Icons::glyph("archive"));archive->menuAction()->setProperty("glyph","archive");
    archive->menuAction()->setObjectName("archiveCommands");
    menu->presentCommand(archive->menuAction());
    const auto add=[archive,host](const QString &name,const QString &text,const std::function<void()> &callback){auto *action=archive->addAction(text);action->setObjectName(name);
        action->setIcon(Icons::glyph(name.startsWith("archiveCreate")?"plus":name=="archiveTest"?"check":name=="archiveOpen"?"folder":"download"));
        action->setProperty("glyph",name.startsWith("archiveCreate")?"plus":name=="archiveTest"?"check":name=="archiveOpen"?"folder":"download");archive->presentCommand(action);
        QObject::connect(action,&QAction::triggered,host,callback);return action;};
    bool readable=!paths.isEmpty();for(const auto &path:paths)readable&=FileArchive::readableName(path,directories.contains(path));
    if(readable){
    auto *openAction=add("archiveOpen",label(u"\u6253\u5f00\u538b\u7f29\u5305"),[host,paths]{open(host,paths.first());});openAction->setEnabled(paths.size()==1);
    auto *formats=archive->addSubMenu(label(u"\u6253\u5f00\u538b\u7f29\u5305\u4e3a"));formats->menuAction()->setEnabled(paths.size()==1);
    formats->menuAction()->setIcon(Icons::glyph("folder"));
    formats->menuAction()->setProperty("glyph","folder");archive->presentCommand(formats->menuAction());
    for(const QString format:{"7z","zip","tar","gzip","bzip2","xz"}){auto *action=formats->addAction(format);action->setIcon(Icons::glyph("archive"));QObject::connect(action,&QAction::triggered,host,[host,paths,format]{open(host,paths.first(),format);});}
    archive->addSeparator();
    add("archiveExtract",label(u"\u63d0\u53d6\u6587\u4ef6\u2026"),[host,paths]{AppDialog::selectPaths(host,AppDialog::FileSelection::Directory,label(u"\u63d0\u53d6\u5230"),QFileInfo(paths.first()).absolutePath(),{},
        [owner=QPointer<QWidget>(host),paths](const QStringList &chosen){if(owner&&!chosen.isEmpty())extractTo(owner,paths,chosen.first());});});
    add("archiveExtractHere",label(u"\u63d0\u53d6\u5230\u5f53\u524d\u4f4d\u7f6e"),[host,paths]{extractTo(host,paths,QFileInfo(paths.first()).absolutePath());});
    add("archiveExtractNamed",label(u"\u63d0\u53d6\u5230\u540c\u540d\u6587\u4ef6\u5939"),[host,paths]{extractNamed(host,paths);});
    add("archiveTest",label(u"\u6d4b\u8bd5\u538b\u7f29\u5305"),[host,paths]{FileArchive::Request request;request.operation=FileArchive::Operation::Test;request.sources=paths;submit(host,request);});
    archive->addSeparator();
    }
    add("archiveCreate",label(u"\u6dfb\u52a0\u5230\u538b\u7f29\u5305\u2026"),[host,paths]{create(host,paths,false,true);});
    add("archiveCreate7z",label(u"\u6dfb\u52a0\u5230 7z \u538b\u7f29\u5305"),[host,paths]{create(host,paths,false,false);});
    add("archiveCreateZip",label(u"\u6dfb\u52a0\u5230 zip \u538b\u7f29\u5305"),[host,paths]{create(host,paths,true,false);});
}
}
