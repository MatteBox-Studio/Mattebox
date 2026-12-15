#include "runtime/file_archive.h"
#include "runtime/archive_process.h"
#include "runtime/file_operations.h"
#include "runtime/runtime_paths.h"
#include "runtime/document_preview.h"
#include "ui/controls/file_document_preview.h"
#include "ui/controls/markdown_view.h"
#include "ui/pages/archive_files_page.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/file_table.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/file_browser.h"
#include "ui/delegates/file_delegate.h"
#include "ui/models/file_model.h"
#include "ui/models/local_files.h"
#include <QAbstractProxyModel>
#include <QMimeData>
#include <QUrl>
#include <QDragEnterEvent>
#include <QDropEvent>
#include "ui/pages/files_page.h"
#include <QComboBox>
#include <QFormLayout>
#include <QRandomGenerator>
#include "ui/controls/text_input.h"
#include "ui/controls/action_button.h"
#include "ui/controls/selectable_label.h"
#include "ui/windows/child_window_host.h"
#include "ui/theme/theme.h"
#include "ui/controls/scroll_style.h"
#include "ui/controls/surface.h"
#include <QAbstractScrollArea>
#include <QScrollArea>
#include <QScrollBar>
#include <QEnterEvent>
#include <QApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QTimer>
#include "ui/controls/check_box.h"
#include <QLabel>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QtTest>
#include "miniz.h"
#include <QtEndian>
#include <QCryptographicHash>
#include <QScopeGuard>
#include <QVariantAnimation>
#include "windowing/frameless_window.h"
#include "runtime/log_export.h"
#include "runtime/runtime_log.h"
#include <algorithm>
#include <array>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif
#include "helpers/thumbnail_memory_evidence.h"

class ArchiveContextProbe final:public QObject {
public:
    std::function<void(QMenu *)> shown;
    bool eventFilter(QObject *object,QEvent *event)override{
        if(event->type()==QEvent::Show)if(auto *menu=qobject_cast<QMenu *>(object);menu&&menu->objectName()=="archiveFileContextMenu"&&shown)shown(menu);
        return false;
    }
};

class ArchiveExternalOpenReceiver final:public QObject {
    Q_OBJECT
public:int calls=0;
public slots:void receive(const QUrl &){++calls;}
};
class FileArchiveTest final:public QObject {
    Q_OBJECT
    QTemporaryDir m_settings;
    static void write(const QString &path,const QByteArray &bytes){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(bytes),bytes.size());}
    static QByteArray read(const QString &path){QFile file(path);if(!file.open(QIODevice::ReadOnly))return {};return file.readAll();}
    static QByteArray linkedZip(const QMap<QByteArray,QByteArray> &links,const QByteArray &payload=QByteArray("payload"),const char *member="folder/leaf.txt"){
        mz_zip_archive zip{};if(!mz_zip_writer_init_heap(&zip,0,0))return {};
        if(!mz_zip_writer_add_mem(&zip,member,payload.constData(),size_t(payload.size()),MZ_BEST_SPEED)){mz_zip_writer_end(&zip);return {};}
        for(auto it=links.cbegin();it!=links.cend();++it)if(!mz_zip_writer_add_mem(&zip,it.key().constData(),it.value().constData(),size_t(it.value().size()),MZ_BEST_SPEED)){mz_zip_writer_end(&zip);return {};}
        void *buffer=nullptr;size_t size=0;if(!mz_zip_writer_finalize_heap_archive(&zip,&buffer,&size)){mz_zip_writer_end(&zip);return {};}
        QByteArray bytes(static_cast<char *>(buffer),qsizetype(size));mz_free(buffer);mz_zip_writer_end(&zip);
        const auto signature=QByteArray::fromHex("504b0102");
        for(int at=bytes.indexOf(signature);at>=0;at=bytes.indexOf(signature,at+46)){
            const int length=qFromLittleEndian<quint16>(reinterpret_cast<const uchar *>(bytes.constData()+at+28));
            if(links.contains(bytes.mid(at+46,length))){bytes[at+5]=3;qToLittleEndian<quint32>(quint32(0120777)<<16,reinterpret_cast<uchar *>(bytes.data()+at+38));}
        }
        return bytes;
    }
private slots:
    void supportedArchiveNamesFollowBundledBackend(){
        for(const auto *suffix:{"7z","zip","zipx","cab","tar","gz","gzip","tgz","tpz","bz2","bzip2","tbz","tbz2","xz","txz","zst","tzst","lzma","lzma86",
            "rar","r00","arj","lzh","lha","cpio","rpm","deb","udeb","ar","iso","udf","dmg","xar","xip","z","taz","001","ova","wim","swm","esd","ppkg","jar","xpi","apk","appx","epub","ipa"}){
            const auto path=QString("sample.")+suffix;QVERIFY2(FileArchive::readableName(path,false),suffix);
            QVERIFY(!FileArchive::readableName(path,true));QVERIFY(FileArchive::readableName(path.toUpper(),false));
        }
        QVERIFY(!FileArchive::readableName("sample.lz",false));QVERIFY(!FileArchive::readableName("sample.txt",false));
    }
    void rarArchiveUsesBundledBackend(){
        QTemporaryDir temp;QVERIFY(temp.isValid());const auto archive=temp.filePath("sample.rar");
        write(archive,QByteArray::fromHex("526172211a0700cf907300000d00000000000000eb7c7400802b001a0000001a00000002fa593d4c0000000014300b0020000000666978747572652e74787443526f756e6465644672616d652052415220666978747572650a04b07b00000700"));
        FileArchive::Request request;request.sources={archive};
        for(auto operation:{FileArchive::Operation::List,FileArchive::Operation::Test}){
            request.operation=operation;const auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        }
        request.operation=FileArchive::Operation::Extract;request.destination=temp.filePath("output");
        const auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QCOMPARE(read(temp.filePath("output/fixture.txt")),QByteArray("CRoundedFrame RAR fixture\n"));
    }
#ifdef Q_OS_WIN
    void hiddenDirectoryAttributesRemainDirectories(){
        QTemporaryDir temp;QVERIFY(temp.isValid());
        const auto folder=temp.filePath("hidden");QVERIFY(QDir().mkdir(folder));
        write(QDir(folder).filePath("child.txt"),"content");
        const auto native=QDir::toNativeSeparators(folder);
        QVERIFY(SetFileAttributesW(reinterpret_cast<const wchar_t *>(native.utf16()),FILE_ATTRIBUTE_HIDDEN|FILE_ATTRIBUTE_DIRECTORY));
        const auto restore=qScopeGuard([&]{SetFileAttributesW(reinterpret_cast<const wchar_t *>(native.utf16()),FILE_ATTRIBUTE_NORMAL);});
        FileArchive::Request request;request.operation=FileArchive::Operation::Create7z;
        request.sources={folder};request.destination=temp.filePath("hidden.7z");
        auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        request.operation=FileArchive::Operation::List;request.sources={request.destination};request.destination.clear();
        result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        const auto directory=std::find_if(result.entries.cbegin(),result.entries.cend(),[](const auto &entry){return entry.path=="hidden";});
        QVERIFY(directory!=result.entries.cend());QVERIFY(directory->directory);
        request.operation=FileArchive::Operation::Extract;request.destination=temp.filePath("output");
        result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QCOMPARE(read(QDir(request.destination).filePath("hidden/child.txt")),QByteArray("content"));
    }
    void suppliedRealArchiveListsEveryHiddenDirectory(){
        const auto archive=qEnvironmentVariable("CRF_ARCHIVE_ACCEPTANCE");
        if(archive.isEmpty())QSKIP("Set CRF_ARCHIVE_ACCEPTANCE for a real archive acceptance run");
        QVERIFY2(QFileInfo(archive).isFile(),qPrintable(archive));
        FileArchive::Request request;request.operation=FileArchive::Operation::List;request.sources={archive};
        const auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QVERIFY(!result.entries.isEmpty());
        for(const auto &entry:result.entries)if(entry.path.contains("/.git/")||entry.path.endsWith("/.git")){
            const auto parent=entry.path.left(entry.path.indexOf("/.git")+5);
            const auto found=std::find_if(result.entries.cbegin(),result.entries.cend(),[&](const auto &candidate){return candidate.path==parent;});
            QVERIFY(found!=result.entries.cend());QVERIFY(found->directory);
        }
    }
#endif
    void namedBatchSeparatesMembersAndPreflightsAllDestinations_data(){
        QTest::addColumn<bool>("differentParents");QTest::addColumn<bool>("second7z");QTest::addColumn<bool>("conflict");
        for(bool parents:{false,true})for(bool format:{false,true})for(bool conflict:{false,true})
            QTest::newRow(qPrintable(QString("parents-%1-7z-%2-conflict-%3").arg(parents).arg(format).arg(conflict)))<<parents<<format<<conflict;
    }
    void namedBatchSeparatesMembersAndPreflightsAllDestinations(){
        QFETCH(bool,differentParents);QFETCH(bool,second7z);QFETCH(bool,conflict);QTemporaryDir files;QDir root(files.path());
        QVERIFY(root.mkpath("left"));QVERIFY(root.mkpath("right"));
        const auto first=root.filePath("left/A.zip");
        const auto second=root.filePath(QString(differentParents?"right/A.":"left/B.")+(second7z?"7z":"zip"));
        write(first,linkedZip({},"alpha"));
        if(second7z){
            QVERIFY(root.mkpath("input/folder"));write(root.filePath("input/folder/leaf.txt"),"beta");
            FileArchive::Request create;create.operation=FileArchive::Operation::Create7z;create.sources={root.filePath("input/folder")};create.destination=second;
            const auto result=FileArchive::perform(create);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));QCOMPARE(result.outputPaths,QStringList{second});
        }else write(second,linkedZip({},"beta"));
        const auto firstTarget=FileArchive::namedDestination(first),secondTarget=FileArchive::namedDestination(second);
        if(conflict){QVERIFY(QDir().mkpath(QDir(secondTarget).filePath("folder")));write(QDir(secondTarget).filePath("folder/leaf.txt"),"original");}
        FileArchive::Request request;request.operation=FileArchive::Operation::Extract;request.sources={first,second};request.extractionLayout=FileArchive::ExtractionLayout::AlongsideEachArchive;
        auto result=FileArchive::perform(request);
        if(conflict){
            QCOMPARE(result.status,FileArchive::Status::ConfirmOverwrite);QVERIFY(!QFileInfo::exists(firstTarget));QCOMPARE(read(QDir(secondTarget).filePath("folder/leaf.txt")),QByteArray("original"));
            request.overwrite=true;result=FileArchive::perform(request);
        }
        QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QCOMPARE(read(QDir(firstTarget).filePath("folder/leaf.txt")),QByteArray("alpha"));QCOMPARE(read(QDir(secondTarget).filePath("folder/leaf.txt")),QByteArray("beta"));
        QVERIFY(result.outputPaths.contains(firstTarget));QVERIFY(result.outputPaths.contains(secondTarget));QCOMPARE(result.outputPaths.size(),2);
        QVERIFY(result.changedDirectories.contains(QFileInfo(firstTarget).absolutePath()));QVERIFY(result.changedDirectories.contains(QFileInfo(secondTarget).absolutePath()));
    }
    void namedBatchRollbackRestoresEarlierOverwrites(){
        QTemporaryDir files;QDir root(files.path());write(root.filePath("A.zip"),linkedZip({},"alpha"));write(root.filePath("B.zip"),linkedZip({},"beta"));
        QVERIFY(root.mkpath("A/folder"));const auto overwritten=root.filePath("A/folder/leaf.txt");write(overwritten,"original");
        FileArchive::Request request;request.operation=FileArchive::Operation::Extract;request.sources={root.filePath("A.zip"),root.filePath("B.zip")};request.extractionLayout=FileArchive::ExtractionLayout::AlongsideEachArchive;request.overwrite=true;
        const auto result=FileArchive::perform(request,[&]{return read(overwritten)==QByteArray("alpha");});
        QCOMPARE(result.status,FileArchive::Status::Cancelled);QCOMPARE(read(overwritten),QByteArray("original"));QVERIFY(!QFileInfo::exists(root.filePath("B")));QVERIFY(result.recoveryDirectory.isEmpty());
    }
    void namedBatchKeepsGenuineTargetCollisionsAndCommonDestinationChecks(){
        QTemporaryDir files;QDir root(files.path());write(root.filePath("A.zip"),linkedZip({},"alpha"));write(root.filePath("A.7z"),linkedZip({},"beta"));
        FileArchive::Request request;request.operation=FileArchive::Operation::Extract;request.sources={root.filePath("A.zip"),root.filePath("A.7z")};request.extractionLayout=FileArchive::ExtractionLayout::AlongsideEachArchive;
        auto result=FileArchive::perform(request);QCOMPARE(result.status,FileArchive::Status::Failed);QVERIFY(!QFileInfo::exists(root.filePath("A")));
        request.extractionLayout=FileArchive::ExtractionLayout::IntoDirectory;request.destination=root.filePath("common");result=FileArchive::perform(request);QCOMPARE(result.status,FileArchive::Status::Failed);QVERIFY(!QFileInfo::exists(root.filePath("common")));
    }
    void namedBatchRejectsOverlappingNestedOutputPlansBeforeCommit(){
        QTemporaryDir files;QDir root(files.path());QVERIFY(root.mkpath("A"));
        write(root.filePath("A.zip"),linkedZip({},"alpha"));write(root.filePath("A/folder.zip"),linkedZip({},"beta","leaf.txt"));
        FileArchive::Request request;request.operation=FileArchive::Operation::Extract;request.extractionLayout=FileArchive::ExtractionLayout::AlongsideEachArchive;
        request.sources={root.filePath("A.zip"),root.filePath("A/folder.zip")};
        const auto result=FileArchive::perform(request);QCOMPARE(result.status,FileArchive::Status::Failed);QCOMPARE(result.message,QString("Named extraction targets contain conflicting paths"));
        QVERIFY(!QFileInfo::exists(root.filePath("A/folder")));QVERIFY(QFileInfo::exists(root.filePath("A/folder.zip")));
    }
    void namedBatchMenuUsesTheSamePerArchiveDestinationOwner_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void namedBatchMenuUsesTheSamePerArchiveDestinationOwner(){
        QFETCH(int,mode);QTemporaryDir files;write(files.filePath("A.zip"),linkedZip({},"alpha"));write(files.filePath("B.zip"),linkedZip({},"beta"));
        FilesPage page(nullptr,nullptr,true);page.resize(1000,650);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));QVERIFY(page.browser()->navigate(files.path()));page.browser()->setMode(FileBrowser::Mode(mode));
        QTRY_VERIFY(page.browser()->localFiles()->isDirectoryLoaded(files.path()));
        AppMenu menu(&page);ArchiveFilesPage::addCommands(&menu,&page,{files.filePath("A.zip"),files.filePath("B.zip")});
        auto *action=menu.findChild<QAction *>("archiveExtractNamed");QVERIFY(action);action->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(read(files.filePath("A/folder/leaf.txt")),QByteArray("alpha"),15000);QTRY_COMPARE_WITH_TIMEOUT(read(files.filePath("B/folder/leaf.txt")),QByteArray("beta"),15000);
        QTRY_COMPARE(FileOperations::instance()->pendingCount(),0);
        QTRY_VERIFY(page.browser()->localFiles()->index(files.filePath("A")).isValid());QTRY_VERIFY(page.browser()->localFiles()->index(files.filePath("B")).isValid());
    }

    void promisedNativeUrlsRetainTheirTypedRepresentation(){
        QObject owner;const auto url=QUrl::fromLocalFile(QDir::tempPath()+"/fixture.txt");
        std::unique_ptr<QMimeData> data(FileDragSource::promise(&owner,{"text/uri-list"},[url](FileDragSource::Complete done){auto *value=new QMimeData;value->setUrls({url});done(value);}));
        QCOMPARE(data->urls(),QList<QUrl>{url});QVERIFY(!data->data("text/uri-list").isEmpty());
    }
    void archiveMemberPreviewUsesBoundedMemoryWithoutPlaintextTempFiles(){
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("input"));const QByteArray body("archive preview payload");write(root.filePath("input/member.txt"),body);
        FileArchive::Request create;create.operation=FileArchive::Operation::CreateZip;create.sources={root.filePath("input")};create.destination=root.filePath("preview.zip");
        QCOMPARE(FileArchive::perform(create).status,FileArchive::Status::Success);FileArchive::Request request;request.sources={create.destination};QByteArray bytes;
        const auto before=QDir(RuntimePaths::userConfigDirectory()).entryList(QDir::AllEntries|QDir::NoDotAndDotDot,QDir::Name);
        QCOMPARE(FileArchive::readMember(request,"input/member.txt",&bytes).status,FileArchive::Status::Success);QCOMPARE(bytes,body);
        const auto preview=DocumentPreview::readBytes(bytes,"member.txt",std::make_shared<std::atomic_bool>(false));QCOMPARE(preview.text,QString::fromUtf8(body));
        QCOMPARE(QDir(RuntimePaths::userConfigDirectory()).entryList(QDir::AllEntries|QDir::NoDotAndDotDot,QDir::Name),before);
        bytes.fill('\0');bytes.clear();
    }
    void archiveWindowReusesSharedPreviewForSelectedMember(){
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("input"));const QByteArray body("selected archive member preview");write(root.filePath("input/member.txt"),body);
        FileArchive::Request create;create.operation=FileArchive::Operation::CreateZip;create.sources={root.filePath("input")};create.destination=root.filePath("preview-window.zip");QCOMPARE(FileArchive::perform(create).status,FileArchive::Status::Success);
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));ArchiveFilesPage::open(&host,create.destination);
        QWidget *page=nullptr;for(auto *window:QApplication::topLevelWidgets())if(auto *found=window->findChild<QWidget *>("archiveFilesPage"))page=found;QVERIFY(page);
        auto *browser=page->findChild<FileBrowser *>();auto *preview=page->findChild<FileDocumentPreview *>();QVERIFY(browser&&preview);QTRY_VERIFY_WITH_TIMEOUT(browser->activeView()->model()->rowCount()>0,15000);
        browser->selectIds({"input/member.txt"});preview->setExpanded(true);auto *text=dynamic_cast<MarkdownView *>(page->findChild<QWidget *>("documentPreviewText"));QVERIFY(text);
        QTRY_VERIFY_WITH_TIMEOUT(text->toPlainText().contains(QString::fromUtf8(body)),15000);preview->setExpanded(false);QTRY_COMPARE_WITH_TIMEOUT(DocumentPreview::activeRequests(),0,15000);
        QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }
    void archivePreviewRejectsDirectoriesWithoutFallingBackToLocalPaths(){
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("input/folder"));write(root.filePath("input/folder/member.txt"),"payload");
        FileArchive::Request create;create.operation=FileArchive::Operation::Create7z;create.sources={root.filePath("input")};create.destination=root.filePath("preview-directory.7z");QCOMPARE(FileArchive::perform(create).status,FileArchive::Status::Success);
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));ArchiveFilesPage::open(&host,create.destination);
        QWidget *page=nullptr;for(auto *window:QApplication::topLevelWidgets())if(auto *found=window->findChild<QWidget *>("archiveFilesPage"))page=found;QVERIFY(page);
        auto *browser=page->findChild<FileBrowser *>();auto *preview=page->findChild<FileDocumentPreview *>();QVERIFY(browser&&preview);QTRY_VERIFY_WITH_TIMEOUT(browser->activeView()->model()->rowCount()>0,15000);
        browser->selectIds({"input/folder"});preview->setExpanded(true);auto *text=dynamic_cast<MarkdownView *>(page->findChild<QWidget *>("documentPreviewText"));QVERIFY(text);
        QTest::qWait(200);QVERIFY(!text->toPlainText().contains(QString::fromUtf16(u"\u65e0\u6cd5\u8bfb\u53d6")));QCOMPARE(DocumentPreview::activeRequests(),0);
        QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }
    void archivePromiseDropsIntoEveryBrowserModeWithoutEarlyDataRendering(){
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("input"));write(root.filePath("input/payload.txt"),"archive payload");
        FileArchive::Request request;request.operation=FileArchive::Operation::CreateZip;request.sources={root.filePath("input")};request.destination=root.filePath("drop.zip");
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Success);
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));ArchiveFilesPage::open(&host,request.destination);
            QWidget *page=nullptr;for(auto *window:QApplication::topLevelWidgets())if(auto *found=window->findChild<QWidget *>("archiveFilesPage"))page=found;QVERIFY(page);
            auto *browser=page->findChild<FileBrowser *>();QVERIFY(browser);QTRY_VERIFY_WITH_TIMEOUT(browser->activeView()->model()->rowCount()>0,15000);
            auto *model=browser->activeView()->model();while(auto *proxy=qobject_cast<QAbstractProxyModel *>(model))model=proxy->sourceModel();auto *provider=dynamic_cast<FileDragSource *>(model);QVERIFY(provider);
            QMimeData *raw=nullptr;provider->prepareDragData({"input/payload.txt"},[&](QMimeData *data){raw=data;});std::unique_ptr<QMimeData> payload(raw);QVERIFY(payload);QVERIFY(payload->hasUrls());
            const auto target=root.filePath(QString("target-%1").arg(int(mode)));QVERIFY(QDir().mkpath(target));
            FilesPage receiver(nullptr,nullptr,true);receiver.resize(1000,700);receiver.show();
            QVERIFY(QTest::qWaitForWindowExposed(&receiver));QVERIFY(receiver.browser()->navigate(target));receiver.browser()->setMode(mode);QTRY_VERIFY(receiver.browser()->settleRestoration());
            auto *viewport=receiver.browser()->activeView()->viewport();const auto point=viewport->rect().center();
            QDragEnterEvent enter(point,Qt::CopyAction,payload.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport,&enter);QVERIFY(enter.isAccepted());
            QDropEvent drop(point,Qt::CopyAction,payload.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport,&drop);QVERIFY(drop.isAccepted());
            QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);payload.reset();
            QTRY_COMPARE_WITH_TIMEOUT(read(QDir(target).filePath("payload.txt")),QByteArray("archive payload"),15000);
        }
    }
    void filePromiseStopsRenderingWhenItsOwnerRetires(){
        auto *owner=new QObject;FileDragSource::Complete late;
        std::unique_ptr<QMimeData> data(FileDragSource::promise(owner,{"text/uri-list"},[&](FileDragSource::Complete done){late=std::move(done);QMetaObject::invokeMethod(owner,[owner]{delete owner;},Qt::QueuedConnection);}));
        QVERIFY(data->hasUrls());QVERIFY(data->urls().isEmpty());QVERIFY(late);late(new QMimeData);
        QVERIFY(data->urls().isEmpty());
    }
    void suppliedArchiveDropsIntoAnExistingDirectoryWithoutChangingTheArchive(){
        const auto source=qEnvironmentVariable("FRAME_ARCHIVE_DROP_PROBE");if(source.isEmpty())QSKIP("Optional supplied archive drop fixture");
        const auto original=read(source);QVERIFY(!original.isEmpty());FileArchive::Request listingRequest;listingRequest.sources={source};listingRequest.password=qEnvironmentVariable("FRAME_ARCHIVE_DROP_PASSWORD").toUtf8();
        const auto listing=FileArchive::perform(listingRequest);QCOMPARE(listing.status,FileArchive::Status::Success);QVERIFY(!listing.entries.isEmpty());
        const auto top=listing.entries.first().path.section('/',0,0);QVERIFY(!top.isEmpty());
        QTemporaryDir destination;QVERIFY(QDir(destination.path()).mkpath(top));write(destination.filePath(top+"/.acceptance-keep"),"kept");
        FilesPage receiver(nullptr,nullptr,true);receiver.resize(1000,700);receiver.show();QVERIFY(QTest::qWaitForWindowExposed(&receiver));QVERIFY(receiver.browser()->navigate(destination.path()));
        QTRY_VERIFY(receiver.browser()->settleRestoration());ArchiveFilesPage::open(&receiver,source);
        QWidget *page=nullptr;for(auto *window:QApplication::topLevelWidgets())if(auto *found=window->findChild<QWidget *>("archiveFilesPage"))page=found;QVERIFY(page);
        auto *browser=page->findChild<FileBrowser *>();QVERIFY(browser);
        if(!listingRequest.password.isEmpty()){
            QTRY_VERIFY(page->findChild<QLineEdit *>("archiveReadPassword")&&page->findChild<QLineEdit *>("archiveReadPassword")->isVisible());
            page->findChild<QLineEdit *>("archiveReadPassword")->setText(QString::fromUtf8(listingRequest.password));page->findChild<QAbstractButton *>("archivePasswordConfirm")->click();
        }
        QTRY_VERIFY_WITH_TIMEOUT(browser->activeView()->model()->rowCount()>0,15000);
        auto *model=browser->activeView()->model();while(auto *proxy=qobject_cast<QAbstractProxyModel *>(model))model=proxy->sourceModel();auto *provider=dynamic_cast<FileDragSource *>(model);QVERIFY(provider);
        QMimeData *raw=nullptr;provider->prepareDragData({top},[&](QMimeData *data){raw=data;});std::unique_ptr<QMimeData> payload(raw);QVERIFY(payload);
        auto *viewport=receiver.browser()->activeView()->viewport();const QPoint point(viewport->width()-10,viewport->height()-20);
        QDragEnterEvent enter(point,Qt::CopyAction,payload.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport,&enter);QVERIFY(enter.isAccepted());
        QDropEvent drop(point,Qt::CopyAction,payload.get(),Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(viewport,&drop);QVERIFY(drop.isAccepted());
        QVERIFY(ChildWindowHost::forOwner(&receiver)->closeChildren());payload.reset();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QTRY_VERIFY(receiver.findChild<AppDialog *>("sharedDialogOverlay"));receiver.findChild<AppDialog *>("sharedDialogOverlay")->accept();QTRY_COMPARE_WITH_TIMEOUT(FileOperations::instance()->pendingCount(),0,15000);
        for(const auto &entry:listing.entries)if(!entry.directory&&!entry.link&&!entry.hardLink)QCOMPARE(QFileInfo(destination.filePath(entry.path)).size(),entry.size);
        QCOMPARE(read(destination.filePath(top+"/.acceptance-keep")),QByteArray("kept"));QCOMPARE(read(source),original);
    }
    void archiveRowsExportOnlyTheSelectionAndRetainTheirPayloadAfterClosing(){
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("input/folder"));
        write(root.filePath("input/folder/keep.txt"),"keep");write(root.filePath("input/folder/other.txt"),"other");
        FileArchive::Request request;request.operation=FileArchive::Operation::CreateZip;request.sources={root.filePath("input")};request.destination=root.filePath("export.zip");
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Success);const auto original=read(request.destination);
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));ArchiveFilesPage::open(&host,request.destination);
        QWidget *page=nullptr;for(auto *window:QApplication::topLevelWidgets())if(auto *found=window->findChild<QWidget *>("archiveFilesPage"))page=found;QVERIFY(page);
        auto *browser=page->findChild<FileBrowser *>();QVERIFY(browser);auto *view=browser->activeView();
        QTRY_VERIFY_WITH_TIMEOUT(view->model()->rowCount()>0,15000);QCOMPARE(view->dragDropMode(),QAbstractItemView::DragOnly);QVERIFY(!view->acceptDrops());
        browser->selectIds({"input/folder/keep.txt"});bool inspected=false;ArchiveContextProbe probe;
        probe.shown=[&](QMenu *menu){QMetaObject::invokeMethod(menu,[&,menu]{
            for(const auto &name:{"archiveCopy","archiveOpenSelection","archiveExtractSelection","archiveTest","archiveProperties"}){
                auto *action=menu->findChild<QAction *>(name);QVERIFY(action);QVERIFY(action->isEnabled());
            }inspected=true;menu->close();
        },Qt::QueuedConnection);};qApp->installEventFilter(&probe);
        browser->moreRequested(view->viewport()->mapToGlobal(view->viewport()->rect().center()));QVERIFY(inspected);
        auto *model=view->model();while(auto *proxy=qobject_cast<QAbstractProxyModel *>(model))model=proxy->sourceModel();
        auto *provider=dynamic_cast<FileDragSource *>(model);QVERIFY(provider);QMimeData *raw=nullptr;bool done=false;QSignalSpy exports(FileOperations::instance(),&FileOperations::archiveFinished);
        provider->prepareDragData({"input/folder/keep.txt"},[&](QMimeData *data){raw=data;done=true;});
        QTRY_VERIFY_WITH_TIMEOUT(done,15000);std::unique_ptr<QMimeData> payload(raw);QVERIFY(payload);const auto urls=payload->urls();
        QVERIFY2(urls.size()==1,qPrintable(exports.isEmpty()?QString("no export completion"):exports.last().at(1).value<FileArchive::Result>().message));
        const auto exported=payload->urls().first().toLocalFile();QCOMPARE(read(exported),QByteArray("keep"));
        QVERIFY(!QFileInfo::exists(QFileInfo(exported).absoluteDir().filePath("other.txt")));
        bool cached=false;QMimeData *again=nullptr;provider->prepareDragData({"input/folder/keep.txt"},[&](QMimeData *data){again=data;cached=true;});QVERIFY(cached);delete again;
        QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
        QCOMPARE(read(exported),QByteArray("keep"));QCOMPARE(read(request.destination),original);
        payload.reset();QTRY_VERIFY(!QFileInfo::exists(exported));
    }
    void selectedMembersExtractWithoutTheirUnselectedSiblings(){
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("input/folder"));
        write(root.filePath("input/folder/keep.txt"),"keep");write(root.filePath("input/folder/other.txt"),"other");write(root.filePath("input/outer.txt"),"outer");
        FileArchive::Request create;create.operation=FileArchive::Operation::CreateZip;create.sources={root.filePath("input")};create.destination=root.filePath("selected.zip");
        QCOMPARE(FileArchive::perform(create).status,FileArchive::Status::Success);const auto original=read(create.destination);
        FileArchive::Request request;request.operation=FileArchive::Operation::Extract;request.sources={create.destination};request.destination=root.filePath("output");request.members={"input/folder/keep.txt"};
        const auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QVERIFY(result.changedDirectories.contains(root.filePath("output/input/folder")));
        QCOMPARE(read(root.filePath("output/input/folder/keep.txt")),QByteArray("keep"));QVERIFY(!QFileInfo::exists(root.filePath("output/input/folder/other.txt")));QVERIFY(!QFileInfo::exists(root.filePath("output/input/outer.txt")));
        QCOMPARE(read(create.destination),original);
        request.destination=root.filePath("whole-folder");request.members={"input/folder","input/folder/keep.txt"};QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Success);
        QCOMPARE(read(root.filePath("whole-folder/input/folder/other.txt")),QByteArray("other"));QVERIFY(!QFileInfo::exists(root.filePath("whole-folder/input/outer.txt")));
        request.members={"../outside"};QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Failed);
    }
    void suppliedArchiveExtractionKeepsTheOriginalAndSkipsUnrestorableLinks(){
        const auto source=qEnvironmentVariable("FRAME_ARCHIVE_PROBE_PATH");if(source.isEmpty())QSKIP("Optional user-supplied archive acceptance");
        const auto digest=[&]{QFile file(source);if(!file.open(QIODevice::ReadOnly))return QByteArray();QCryptographicHash hash(QCryptographicHash::Sha256);if(!hash.addData(&file))return QByteArray();return hash.result();};
        const auto before=digest();QVERIFY(!before.isEmpty());QTemporaryDir destination;QVERIFY(destination.isValid());
        FileArchive::Request request;request.sources={source};const auto listing=FileArchive::perform(request);QVERIFY2(listing.status==FileArchive::Status::Success,qPrintable(listing.message));
        request.operation=FileArchive::Operation::Extract;request.destination=destination.path();const auto result=FileArchive::perform(request);
        QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));QCOMPARE(digest(),before);
        QVERIFY(!result.skippedLinks.isEmpty());bool ordinary=false;
        for(const auto &entry:listing.entries)if(!entry.directory&&!entry.link&&!entry.hardLink){QVERIFY(QFileInfo(QDir(destination.path()).filePath(entry.path)).isFile());ordinary=true;}
        QVERIFY(ordinary);qInfo()<<"supplied-archive-extracted-read-only-source"<<listing.entries.size()<<"records"<<result.skippedLinks.size()<<"unrestorable-links-skipped";
    }
    void internalLinksUseNativeSupportAndOutsideOrCyclicLinksAreSkipped(){
        QTemporaryDir temp;const auto bytes=linkedZip({{"file-link","folder/leaf.txt"},{"chain","file-link"},{"directory-link","folder"},{"cycle-a","cycle-b"},{"cycle-b","cycle-a"},{"outside","../outside"}});QVERIFY(!bytes.isEmpty());
        const auto archive=temp.filePath("links.zip");write(archive,bytes);FileArchive::Request request;request.operation=FileArchive::Operation::Extract;request.sources={archive};request.destination=temp.filePath("output");
        const auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QCOMPARE(read(temp.filePath("output/folder/leaf.txt")),QByteArray("payload"));
        for(const auto *name:{"cycle-a","cycle-b","outside"})QVERIFY(result.skippedLinks.contains(QString::fromLatin1(name)));
        for(const auto *name:{"file-link","chain","directory-link"}){
            const auto path=temp.filePath(QString("output/")+QString::fromLatin1(name));
#ifndef Q_OS_WIN
            QVERIFY(!result.skippedLinks.contains(QString::fromLatin1(name)));
#endif
            if(!result.skippedLinks.contains(QString::fromLatin1(name))){QVERIFY(QFileInfo(path).isSymLink());QCOMPARE(read(QString::fromLatin1(name)=="directory-link"?path+"/leaf.txt":path),QByteArray("payload"));}
        }
        QVERIFY(!QFileInfo::exists(temp.filePath("outside")));QCOMPARE(read(archive),bytes);
    }
    void archiveOpensItsChildImmediatelyAndPromptsForPasswordInsideIt(){
        QTemporaryDir temp;write(temp.filePath("one.txt"),"one");FileArchive::Request request;
        request.operation=FileArchive::Operation::Create7z;request.sources={temp.filePath("one.txt")};request.destination=temp.filePath("encrypted.7z");request.password="inside-password";
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Success);
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));ArchiveFilesPage::open(&host,request.destination);
        QWidget *page=nullptr;for(auto *window:QApplication::topLevelWidgets())if(auto *found=window->findChild<QWidget *>("archiveFilesPage"))page=found;
        QVERIFY2(page,"Opening creates the shared child immediately, before directory enumeration");QVERIFY(!host.findChild<AppDialog *>("sharedDialogOverlay"));
        QPointer<QLineEdit> password=page->findChild<QLineEdit *>("archiveReadPassword");QVERIFY(password);QTRY_VERIFY_WITH_TIMEOUT(password->isVisible(),20000);
        auto *confirm=dynamic_cast<ActionButton *>(page->findChild<QAbstractButton *>("archivePasswordConfirm"));QVERIFY(confirm);QVERIFY(confirm->isVisible());
        QVERIFY(confirm->mapTo(page,QPoint()).x()>=password->mapTo(page,password->rect().topRight()).x());
        QVERIFY(qAbs(confirm->mapTo(page,confirm->rect().center()).y()-password->mapTo(page,password->rect().center()).y())<=1);
        auto *status=page->findChild<QLabel *>("archiveReadStatus");QVERIFY(status);QVERIFY(status->alignment().testFlag(Qt::AlignHCenter));
        {SelectableLabel inherited(status->parentWidget());QCOMPARE(status->font(),inherited.font());}
        QVERIFY(page->window()->grab().save(QCoreApplication::applicationDirPath()+"/archive-password-cover.png"));
        password->setText("wrong");QTest::keyClick(password,Qt::Key_Return);QTRY_COMPARE_WITH_TIMEOUT(FileOperations::instance()->pendingCount(),0,20000);QVERIFY(password->isVisible());
        password->setText("inside-password");QTest::keyClick(password,Qt::Key_Return);auto *view=page->findChild<QTreeView *>();QVERIFY(view);
        QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(),1,20000);QVERIFY(!password);QCOMPARE(view->viewport()->findChildren<QWidget *>().size(),0);QVERIFY(!page->findChild<AppDialog *>("sharedDialogOverlay"));
        QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());QTRY_COMPARE(FileOperations::instance()->pendingCount(),0);
    }
    void archiveReadFailureRetriesInTheSameSharedChild(){
        QTemporaryDir temp;const auto path=temp.filePath("retry.7z");write(path,"broken archive");
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));ArchiveFilesPage::open(&host,path);
        QWidget *page=nullptr;for(auto *window:QApplication::topLevelWidgets())if(auto *found=window->findChild<QWidget *>("archiveFilesPage"))page=found;QVERIFY(page);
        QPointer<QAbstractButton> retry=page->findChild<QAbstractButton *>("archiveReadRetryActionButton");QVERIFY(retry);QTRY_VERIFY_WITH_TIMEOUT(retry->isVisible(),20000);
        auto *panel=retry->parentWidget();QVERIFY(panel);QVERIFY2(panel->rect().contains(retry->geometry()),
            qPrintable(QString("panel=%1x%2 retry=%3,%4 %5x%6").arg(panel->width()).arg(panel->height())
                .arg(retry->x()).arg(retry->y()).arg(retry->width()).arg(retry->height())));
        QCOMPARE(retry->size(),retry->sizeHint());
        auto *readPanel=page->findChild<QWidget *>("archiveReadPanel");QVERIFY(readPanel);
        QVERIFY2(readPanel->width()>=Theme::dp(260),qPrintable(QString("panel=%1 minimum=%2 expected=%3")
            .arg(readPanel->width()).arg(readPanel->minimumWidth()).arg(Theme::dp(260))));
        write(temp.filePath("one.txt"),"one");FileArchive::Request request;request.operation=FileArchive::Operation::Create7z;request.sources={temp.filePath("one.txt")};request.destination=path;request.overwrite=true;
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Success);retry->click();
        auto *view=page->findChild<QTreeView *>();QVERIFY(view);QTRY_COMPARE_WITH_TIMEOUT(view->model()->rowCount(),1,20000);QVERIFY(!retry);
        QVERIFY(!host.findChild<AppDialog *>("sharedDialogOverlay"));QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());
    }
    void archiveFoldersReuseTheSharedTrailingExpansionAction(){
        QTemporaryDir temp;const auto archive=temp.filePath("nested.zip");write(archive,linkedZip({},"child","folder/child.txt"));
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));ArchiveFilesPage::open(&host,archive);
        QWidget *page=nullptr;for(auto *window:QApplication::topLevelWidgets())if(auto *found=window->findChild<QWidget *>("archiveFilesPage"))page=found;QVERIFY(page);
        auto *tree=page->findChild<FileTree *>();QVERIFY(tree);QTRY_COMPARE_WITH_TIMEOUT(tree->model()->rowCount(tree->rootIndex()),1,20000);
        const auto folder=tree->model()->index(0,0,tree->rootIndex());QVERIFY(folder.data(FileModel::FolderRole).toBool());
        const auto point=tree->visualRect(folder).center();
        QMouseEvent move(QEvent::MouseMove,QPointF(point),QPointF(tree->viewport()->mapToGlobal(point)),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
        QApplication::sendEvent(tree->viewport(),&move);
        auto *panel=tree->viewport()->findChild<QWidget *>("fileRowCommands");QVERIFY(panel);
        const auto placement=FileDelegate::nameSlots(tree,folder);QVERIFY(!placement.expand.isEmpty());QVERIFY(placement.open.isEmpty());QVERIFY(placement.extract.isEmpty());
        QCOMPARE(panel->geometry(),placement.expand);QVERIFY(!panel->findChild<QAction *>("rowOpenInNewWindow"));
        auto *toggle=panel->findChild<QAction *>("rowToggleExpanded");QVERIFY(toggle);QVERIFY(!tree->isExpanded(folder));toggle->trigger();QVERIFY(tree->isExpanded(folder));
        toggle->trigger();QVERIFY(!tree->isExpanded(folder));
        QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());
    }
    void linkMetadataCanBeBrowsedButNotExtracted(){
        QTemporaryDir temp;mz_zip_archive zip{};QVERIFY(mz_zip_writer_init_heap(&zip,0,0));
        QVERIFY(mz_zip_writer_add_mem(&zip,"link","target",6,MZ_BEST_SPEED));QVERIFY(mz_zip_writer_add_mem(&zip,"ordinary.txt","data",4,MZ_BEST_SPEED));void *buffer=nullptr;size_t size=0;
        QVERIFY(mz_zip_writer_finalize_heap_archive(&zip,&buffer,&size));QByteArray bytes(static_cast<char *>(buffer),qsizetype(size));mz_free(buffer);mz_zip_writer_end(&zip);
        const int central=bytes.indexOf(QByteArray::fromHex("504b0102"));QVERIFY(central>=0);
        bytes[central+5]=3;qToLittleEndian<quint32>(quint32(0120777)<<16,reinterpret_cast<uchar *>(bytes.data()+central+38));
        const auto path=temp.filePath("link.zip");write(path,bytes);FileArchive::Request request;request.sources={path};
        const auto result=FileArchive::perform(request);QCOMPARE(result.status,FileArchive::Status::Success);QCOMPARE(result.entries.size(),2);
        request.operation=FileArchive::Operation::Extract;request.destination=temp.filePath("output");
        const auto extracted=FileArchive::perform(request);QCOMPARE(extracted.status,FileArchive::Status::Success);QCOMPARE(extracted.skippedLinks,QStringList{"link"});
        QVERIFY(!QFileInfo::exists(temp.filePath("output/link")));QCOMPARE(read(temp.filePath("output/ordinary.txt")),QByteArray("data"));QCOMPARE(read(path),bytes);
        const auto supplied=qEnvironmentVariable("FRAME_ARCHIVE_PROBE_PATH");if(!supplied.isEmpty()){
            FileArchive::Request probe;probe.sources={supplied};const auto before=QFileInfo(supplied).lastModified();const auto inventory=FileArchive::perform(probe);
            QCOMPARE(inventory.status,FileArchive::Status::Success);QVERIFY(!inventory.entries.isEmpty());QCOMPARE(QFileInfo(supplied).lastModified(),before);qInfo()<<"supplied-archive-read-only-entry-count"<<inventory.entries.size();
        }
    }
    void compressionChoicesHaveHumanReadableNames(){
        QTemporaryDir temp;QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);ArchiveFilesPage::addCommands(&menu,&host,{temp.path()},{temp.path()});menu.findChild<QAction *>("archiveCreate")->trigger();
        auto *dialog=host.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
        auto *levels=dialog->findChild<QComboBox *>("archiveCompression");QVERIFY(levels);QCOMPARE(levels->count(),6);
        const int values[]{0,1,3,5,7,9};
        for(int i=0;i<6;++i){QCOMPARE(levels->itemData(i).toInt(),values[i]);QVERIFY(levels->itemText(i).size()>4);}
        QVERIFY(levels->currentText().contains(QString::fromUtf16(u"\u6807\u51c6")));
        auto *volume=dialog->findChild<QLineEdit *>("archiveVolumeSize");QVERIFY(volume&&volume->isVisible());
        auto *units=dialog->findChild<QComboBox *>("archiveVolumeUnit");QVERIFY(units);
        QCOMPARE(units->itemText(0),QString("MB"));QCOMPARE(units->itemText(1),QString("GB"));
        QVERIFY(volume->text().isEmpty());
        volume->setText("abc");QVERIFY(!volume->hasAcceptableInput());
        volume->setText("1");QVERIFY(volume->hasAcceptableInput());
        auto *format=dialog->findChild<QComboBox *>("archiveFormat");QVERIFY(format);
        auto *original=dialog->findChild<QAbstractButton *>("archiveOriginal7z");QVERIFY(original&&original->isVisible());
        QVERIFY(original->mapTo(dialog,QPoint()).x()<dialog->primaryButton()->mapTo(dialog,QPoint()).x());
        format->setCurrentIndex(1);QVERIFY(!volume->isVisible());QVERIFY(!original->isVisible());
        format->setCurrentIndex(0);QVERIFY(volume->isVisible());QVERIFY(original->isVisible());
        dialog->close();
    }
    void encryptedVolumeFormReportsRealProgressAndPublishesReadableParts(){
        QTemporaryDir temp;QVERIFY(temp.isValid());const auto source=temp.filePath("payload.bin");
        QFile payload(source);QVERIFY(payload.open(QIODevice::WriteOnly));
        std::array<quint32,65536> block;QRandomGenerator random(123);
        for(int i=0;i<128;++i){random.fillRange(block.data(),block.size());QCOMPARE(payload.write(reinterpret_cast<const char *>(block.data()),sizeof(block)),qint64(sizeof(block)));}
        payload.close();
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);ArchiveFilesPage::addCommands(&menu,&host,{source});
        auto *action=menu.findChild<QAction *>("archiveCreate");QVERIFY(action);action->trigger();
        auto *dialog=host.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
        const auto destination=temp.filePath("volumes.7z");
        dialog->findChild<QLineEdit *>("archiveOutputPath")->setText(destination);
        dialog->findChild<QLineEdit *>("archiveVolumeSize")->setText("4");
        dialog->findChild<QLineEdit *>("archivePassword")->setText("fixture-password");
        auto *operations=FileOperations::instance();
        QSignalSpy progress(operations,&FileOperations::archiveProgress),finished(operations,&FileOperations::archiveFinished);
        quint64 pauseJob=0;
        bool paused=false,resumed=false,reportedSize=false;
        const auto monitor=connect(operations,&FileOperations::archiveProgressDetails,&host,
            [&](quint64 id,const ArchiveProcess::Progress &details){
                reportedSize|=details.inputBytes==32*1024*1024&&details.files==1;
                if(!pauseJob&&details.canPause&&operations->setArchivePaused(id,true))pauseJob=id;
                if(id!=pauseJob)return;
                if(details.paused&&!paused){paused=true;operations->setArchivePaused(id,false);}
                else if(paused&&!details.paused)resumed=true;
            });
        struct OverlayOrder final:QObject {
            QWidget *host=nullptr;
            AppDialog *source=nullptr;
            QStringList events;
            bool eventFilter(QObject *object,QEvent *event)override{
                auto *overlay=qobject_cast<AppDialog *>(object);
                if(!overlay||overlay->parentWidget()!=host)return false;
                if(overlay!=source&&event->type()==QEvent::Show)events.append(QStringLiteral("show progress"));
                if(overlay==source&&event->type()==QEvent::Hide)events.append(QStringLiteral("hide form"));
                return false;
            }
        } order;
        order.host=&host;
        order.source=dialog;
        const auto scrimPixel=[&host]{
            const auto frame=host.grab().toImage();
            const int offset=qRound(8*frame.devicePixelRatio());
            return frame.pixel(offset,offset);
        };
        const auto before=scrimPixel();
        qApp->installEventFilter(&order);
        dialog->accept();
        qApp->removeEventFilter(&order);
        QCOMPARE(order.events,(QStringList{"show progress","hide form"}));
        auto *progressOverlay=host.findChild<AppDialog *>("sharedDialogOverlay");
        QVERIFY(progressOverlay&&progressOverlay->isVisible());
        QVERIFY(progressOverlay->property("archiveJob").toULongLong());
        QCOMPARE(scrimPixel(),before);
        QTRY_VERIFY_WITH_TIMEOUT(!finished.isEmpty(),30000);
        disconnect(monitor);
        QVERIFY(reportedSize);
        if(ArchiveProcess::supportsPause())QVERIFY(paused&&resumed);
        const auto receipt=finished.last();const auto result=receipt[1].value<FileArchive::Result>();
        QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QVERIFY(result.outputPaths.size()>1);QCOMPARE(result.outputPaths.first(),destination+".001");QVERIFY(!QFileInfo::exists(destination));
        bool intermediate=false;for(const auto &row:progress)if(row[0]==receipt[0]&&row[1].toInt()>0&&row[1].toInt()<95)intermediate=true;
        QVERIFY(intermediate);
        FileArchive::Request request;request.operation=FileArchive::Operation::Test;request.sources={result.outputPaths.first()};request.password="fixture-password";
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Success);
        request.operation=FileArchive::Operation::Create7z;request.sources={source};request.destination=destination;request.volumeBytes=4*1024*1024;request.overwrite=true;
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Failed);
    }
    void archiveProgressTransfersAndCancelsThroughSharedWindow(){
        QTemporaryDir temp;write(temp.filePath("one.txt"),QByteArray(1024*1024,'x'));QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);ArchiveFilesPage::addCommands(&menu,&host,{temp.filePath("one.txt")});menu.findChild<QAction *>("archiveCreate7z")->trigger();
        auto *progress=host.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(progress);
        auto *accept=progress->findChild<QAbstractButton *>("dialogAcceptButton");QVERIFY(accept);QVERIFY(!accept->isVisible());
        auto *cancel=progress->findChild<QAbstractButton *>("dialogCancelButton");QVERIFY(cancel);QVERIFY(cancel->isVisible());
        QCOMPARE(progress->findChildren<QAbstractButton *>().size(),3);
        const auto job=progress->property("archiveJob").toULongLong();QVERIFY(job);
        QTest::mouseClick(progress,Qt::LeftButton,Qt::NoModifier,QPoint(2,2));
        auto *windowHost=ChildWindowHost::forOwner(&host);
        const auto key=QStringLiteral("archive-progress:%1").arg(job);
        // Deliver the queued handoff before dispatching the worker receipt.
        auto *operation=host.findChild<QObject *>("archiveOperation");QVERIFY(operation);
        QCoreApplication::sendPostedEvents(operation,QEvent::MetaCall);
        auto *child=windowHost->find(key);QVERIFY(child);
        QVERIFY(child->windowTitle().contains(QDir::toNativeSeparators(temp.filePath("one.txt.7z"))));
        auto *content=child->findChild<QWidget *>("archiveCompressionProgress");QVERIFY(content);
        auto *surface=dynamic_cast<Surface *>(content);QVERIFY(surface);
        for(auto *nested:surface->findChildren<QWidget *>(QString(),Qt::FindDirectChildrenOnly))
            QVERIFY(!dynamic_cast<Surface *>(nested));
        const auto labels=surface->findChildren<QLabel *>();QCOMPARE(labels.size(),18);
        const int oldScale=Theme::scalePercent();
        const auto restoreScale=qScopeGuard([&]{Theme::setScalePercent(oldScale);});
        for(int scale:{100,125,150}){
            Theme::setScalePercent(scale);
            QCOMPARE(surface->contentLayout()->contentsMargins().left(),Theme::dp(Theme::controlSpacing));
            for(auto *label:labels)QCOMPARE(label->font().pixelSize(),Theme::dp(Theme::settingsFontPixels()));
            const auto *footer=child->findChild<QWidget *>("independentWindowFooter");QVERIFY(footer);
            const auto commands=footer->findChildren<QAbstractButton *>();
            QCOMPARE(commands.size(),2);
            QVERIFY(dynamic_cast<ActionButton *>(commands[0])&&dynamic_cast<ActionButton *>(commands[1]));
            QCOMPARE(commands[0]->y(),commands[1]->y());
            QVERIFY(commands[0]->x()<commands[1]->x());
            const auto settle=[&]{QCoreApplication::sendPostedEvents(nullptr,QEvent::LayoutRequest);};
            settle();
            const auto frame=child->geometry();
            const auto title=child->windowTitle();
            const auto contentSize=surface->size();
            QList<QRect> labelBounds;
            for(auto *label:labels)labelBounds.append(label->geometry());
            const auto *last=commands.last();
            const auto footerBounds=last->geometry();
            auto *scroll=qobject_cast<QScrollArea *>(surface->parentWidget()->parentWidget());
            QVERIFY(scroll);
            const auto *body=scroll->parentWidget();
            const QRect buttonInBody(last->mapTo(body,QPoint()),last->size());
            QVERIFY(body->rect().contains(buttonInBody));
            QVERIFY(buttonInBody.top()>scroll->geometry().bottom());
            for(int sample=0;sample<4;++sample){
                const bool longItem=sample==1||sample==2;
                ArchiveProcess::Progress details;
                details.item=longItem?QString(1024,QLatin1Char('W')):QStringLiteral("a.7z");
                details.inputBytes=longItem?123456789012345:1000;
                details.percent=42;
                details.activeMilliseconds=15000;
                details.outputBytes=details.inputBytes/4;
                details.paused=sample==2;
                emit FileOperations::instance()->archiveProgressDetails(job,details);
                emit FileOperations::instance()->archiveProgress(job,longItem?42:8);
                settle();
                QCOMPARE(child->geometry(),frame);
                QCOMPARE(child->windowTitle(),title);
                QCOMPARE(surface->size(),contentSize);
                for(int i=0;i<labels.size();++i)QCOMPARE(labels[i]->geometry(),labelBounds[i]);
                QCOMPARE(last->geometry(),footerBounds);
            }
        }
        auto *cancelCommand=operation->findChild<QAction *>("archiveCancel");QVERIFY(cancelCommand);
        cancelCommand->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(FileOperations::instance()->pendingCount(),0,20000);
        QTRY_VERIFY(!windowHost->find(key));
    }
    void createdArchiveUsesTheSharedResultAttention_data(){
        QTest::addColumn<bool>("zip");QTest::newRow("7z")<<false;QTest::newRow("zip")<<true;
    }
    void createdArchiveUsesTheSharedResultAttention(){
        QFETCH(bool,zip);QTemporaryDir temp;const auto source=temp.filePath("one.txt");write(source,"archive content");
        QWidget host;host.resize(900,600);auto *layout=new QVBoxLayout(&host);auto *browser=new FileBrowser(nullptr,&host);layout->addWidget(browser);host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));QVERIFY(browser->navigate(temp.path()));QTRY_VERIFY(browser->settleRestoration());
        AppMenu menu(&host);ArchiveFilesPage::addCommands(&menu,&host,{source});auto *action=menu.findChild<QAction *>(zip?"archiveCreateZip":"archiveCreate7z");QVERIFY(action);action->trigger();
        const auto output=source+(zip?".zip":".7z");QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(output),30000);
        QTRY_VERIFY_WITH_TIMEOUT(browser->activeView()->property("itemAttentionOwner").value<QObject *>(),30000);
        const auto index=browser->localFiles()->index(output);QVERIFY(index.isValid());
    }
    void invalidSevenZipRetiresProgressAndAllowsAnotherCommand(){
        QTemporaryDir temp,logs;QVERIFY(temp.isValid()&&logs.isValid());
        QVERIFY(RuntimeLog::initialize(logs.path()));
        const auto shutdown=qScopeGuard([]{RuntimeLog::shutdown();});
        const auto bad=temp.filePath("bad.7z"),good=temp.filePath("good.txt");
        write(bad,"invalid archive");write(good,"ok");
        QWidget host;host.resize(900,600);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QSignalSpy receipts(FileOperations::instance(),&FileOperations::archiveFinished);
        ArchiveFilesPage::extractNamed(&host,{bad});
        QTRY_COMPARE_WITH_TIMEOUT(receipts.size(),1,30000);
        const auto failedId=QByteArray::number(receipts.first().first().toULongLong());
        QVERIFY(!QFileInfo::exists(temp.filePath("bad")));
        QTRY_VERIFY(!host.findChild<QObject *>("archiveOperation"));
        auto *error=host.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(error);error->close();
        AppMenu menu(&host);ArchiveFilesPage::addCommands(&menu,&host,{good});
        auto *create=menu.findChild<QAction *>("archiveCreate7z");QVERIFY(create);create->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(good+".7z"),30000);
        QTRY_VERIFY(!host.findChild<QObject *>("archiveOperation"));
        RuntimeLog::shutdown();
        const auto files=QDir(logs.path()).entryList({"runtime-*.log"},QDir::Files);
        QCOMPARE(files.size(),1);
        const auto exported=temp.filePath("diagnostics.zip");
        LogExport exporter;QSignalSpy done(&exporter,&LogExport::finished);
        QVERIFY(exporter.start(exported,{logs.path()}));QTRY_COMPARE(done.size(),1);
        QCOMPARE(done.first().at(1).toString(),QString());
        QFile zip(exported);QVERIFY(zip.open(QIODevice::ReadOnly));const auto bytes=zip.readAll();
        mz_zip_archive archive{};QVERIFY(mz_zip_reader_init_mem(&archive,bytes.constData(),size_t(bytes.size()),0));
        const auto end=qScopeGuard([&]{mz_zip_reader_end(&archive);});
        const int index=mz_zip_reader_locate_file(&archive,("logs/"+files.first()).toUtf8().constData(),nullptr,0);QVERIFY(index>=0);
        mz_zip_archive_file_stat stat{};QVERIFY(mz_zip_reader_file_stat(&archive,index,&stat));
        QByteArray log(qsizetype(stat.m_uncomp_size),Qt::Uninitialized);
        QVERIFY(mz_zip_reader_extract_to_mem(&archive,index,log.data(),size_t(log.size()),0));
        QVERIFY(log.contains("archive-operation id="+failedId+" stage=admitted"));
        QVERIFY(log.contains("archive-operation id="+failedId+" stage=finished status="));
        QVERIFY(log.contains("outputs=0 elapsed-ms="));
        QVERIFY(!log.contains(bad.toUtf8()));
    }
    void extractedArchiveUsesTheSharedTwoPulseAttention(){
        QTemporaryDir input, destination; QVERIFY(input.isValid()&&destination.isValid());
        const auto source=input.filePath("MixedCase.txt"), archive=destination.filePath("bundle.zip");
        write(source,"archive content");
        FileArchive::Request request;request.operation=FileArchive::Operation::CreateZip;
        request.sources={source};request.destination=archive;
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Success);
        QWidget host;host.resize(900,600);auto *layout=new QVBoxLayout(&host);
        auto *browser=new FileBrowser(nullptr,&host);layout->addWidget(browser);host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));QVERIFY(browser->navigate(destination.path()));
        QTRY_VERIFY(browser->settleRestoration());
        ArchiveFilesPage::extractNamed(&host,{archive});
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(destination.filePath("bundle/MixedCase.txt")),30000);
        auto *view=browser->activeView();
        QTRY_VERIFY(view->findChild<QObject *>("itemAttention"));
        auto *motion=view->findChild<QObject *>("itemAttention")->findChild<QVariantAnimation *>();
        QVERIFY(motion);QCOMPARE(motion->loopCount(),2);
        QTRY_VERIFY(motion->currentValue().toReal()>0.);
    }
    void defaultSevenZipCreationIsSolid(){
        QTemporaryDir temp;write(temp.filePath("first.txt"),QByteArray(8192,'a'));write(temp.filePath("second.txt"),QByteArray(8192,'b'));
        FileArchive::Request request;request.operation=FileArchive::Operation::Create7z;request.sources={temp.filePath("first.txt"),temp.filePath("second.txt")};request.destination=temp.filePath("solid.7z");
        const auto result=FileArchive::perform(request);QCOMPARE(result.status,FileArchive::Status::Success);
        QByteArray output;QString error;
        QCOMPARE(ArchiveProcess::run(FileArchive::toolPath(),{"l","-slt","--",request.destination},{},&output,&error),ArchiveProcess::Result::Success);
        QVERIFY(output.contains("Solid = +"));
    }
    void initTestCase(){QVERIFY(m_settings.isValid());QVERIFY(RuntimePaths::initialize(m_settings.path(),false));}
    void offlineExportDetachesResumesCompletesAndRemembersItsPath(){
        QTemporaryDir root;QVERIFY(RuntimePaths::initialize(root.path(),false));
        const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_settings.path(),false);});
        QVERIFY(QDir(root.path()).mkpath("runtime"));
        const QString product="OfflineTest";
#ifdef Q_OS_WIN
        const auto launcher=product+".exe";
#else
        const auto launcher=product;
#endif
        write(root.filePath(launcher),"launcher");write(root.filePath("runtime/update.manifest"),"manifest");write(root.filePath("runtime/update.signature"),"signature");
        write(root.filePath("runtime/data.bin"),QByteArray(8*1024*1024,'x'));
        QWidget host;host.resize(700,500);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));int revealed=0;
        const auto visible=[&]()->AppDialog *{for(auto *dialog:host.findChildren<AppDialog *>())if(dialog->isVisible())return dialog;return nullptr;};
        ArchiveFilesPage::exportOffline(&host,product,[&](const QString &){++revealed;});QVERIFY(visible());
        const auto destination=root.filePath("remembered.7z");visible()->findChild<QLineEdit *>("archiveOutputPath")->setText(destination);visible()->accept();
        QTRY_VERIFY(visible()&&visible()->property("archiveJob").toULongLong());const auto job=visible()->property("archiveJob").toULongLong();
        auto *operations=FileOperations::instance();operations->archiveProgress(job,37);
        const auto pixels=visible()->findChild<QWidget *>("dialogTaskProgress")->grab().toImage();
        QTest::mouseClick(visible(),Qt::LeftButton,Qt::NoModifier,QPoint(1,1));QVERIFY(!visible());
        ArchiveFilesPage::exportOffline(&host,product,[&](const QString &){++revealed;});QVERIFY(visible());
        QCOMPARE(visible()->property("archiveJob").toULongLong(),job);
        QCOMPARE(visible()->findChild<QWidget *>("dialogTaskProgress")->grab().toImage(),pixels);
        visible()->close();QTRY_COMPARE_WITH_TIMEOUT(operations->pendingCount(),0,30000);QTRY_COMPARE(revealed,1);
        QVERIFY(QFileInfo::exists(destination));QVERIFY(host.findChild<QObject *>("sharedToastStack"));
        QTRY_COMPARE(qApp->findChildren<QObject *>("archiveOperation",Qt::FindDirectChildrenOnly).size(),0);
        ArchiveFilesPage::exportOffline(&host,product,[&](const QString &){++revealed;});QVERIFY(visible());
        QCOMPARE(visible()->findChild<QLineEdit *>("archiveOutputPath")->text(),destination);
        const auto cancelledPath=root.filePath("cancelled.7z");visible()->findChild<QLineEdit *>("archiveOutputPath")->setText(cancelledPath);visible()->accept();
        QTRY_VERIFY(visible()&&visible()->property("archiveJob").toULongLong());
        QTest::mouseClick(visible()->findChild<QAbstractButton *>("dialogCancelButton"),Qt::LeftButton);
        QTRY_COMPARE_WITH_TIMEOUT(operations->pendingCount(),0,30000);
        QTRY_VERIFY(visible()&&visible()->findChild<QWidget *>("archiveCreationForm"));
        QTRY_COMPARE(qApp->findChildren<QObject *>("archiveOperation",Qt::FindDirectChildrenOnly).size(),0);
        QCOMPARE(visible()->findChild<QLineEdit *>("archiveOutputPath")->text(),cancelledPath);visible()->close();
    }
    void fileImportAcceptsOneLocalPackageAndRejectsOtherDrops(){
        QWidget host;host.resize(700,500);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));QString selected;
        QPointer<AppDialog> dialog=AppDialog::fileImport(&host,"Import","Drop package",{"7z","crfoffline"},[&](QString path){selected=path;});
        auto *browse=dialog->findChild<QAbstractButton *>("fileImportBrowse");QVERIFY(browse);
        QTRY_VERIFY(browse->isVisible());QVERIFY(!browse->visibleRegion().isEmpty());
        QVERIFY(dialog->rect().contains(QRect(browse->mapTo(dialog,QPoint()),browse->size())));
        QMimeData mime;mime.setUrls({QUrl::fromLocalFile(m_settings.filePath("test.txt"))});
        QDragEnterEvent invalid(QPoint(20,20),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(dialog,&invalid);QVERIFY(!invalid.isAccepted());
        const auto path=m_settings.filePath("package.7z");mime.setUrls({QUrl::fromLocalFile(path)});
        QDragEnterEvent moveOnly(QPoint(20,20),Qt::MoveAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(dialog,&moveOnly);QVERIFY(!moveOnly.isAccepted());
        QDragEnterEvent enter(QPoint(20,20),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(dialog,&enter);QVERIFY(enter.isAccepted());
        QDropEvent drop(QPointF(20,20),Qt::CopyAction,&mime,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(dialog,&drop);
        QVERIFY(drop.isAccepted());QTRY_COMPARE(selected,path);QTRY_VERIFY(!dialog||!dialog->isVisible());
    }
    void importBrowseButtonActuallyChoosesAFile(){
        QWidget host;host.resize(700,500);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto path=m_settings.filePath("chosen.7z");write(path,"archive");QString selected;
        const bool previous=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,true);
        const auto restore=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,previous);});
        QPointer<AppDialog> dialog=AppDialog::fileImport(&host,"Import","Drop or browse",{"7z"},[&](QString value){selected=value;});
        auto *browse=dialog->findChild<QAbstractButton *>("fileImportBrowse");QVERIFY(browse);QTRY_VERIFY(browse->isVisible());
        QTimer::singleShot(0,&host,[&]{
            for(auto *top:QApplication::topLevelWidgets())if(auto *chooser=qobject_cast<QFileDialog *>(top)){
                chooser->selectFile(path);QMetaObject::invokeMethod(chooser,"accept",Qt::QueuedConnection);return;
            }
        });
        QTest::mouseClick(browse,Qt::LeftButton);QTRY_COMPARE(selected,path);QTRY_VERIFY(!dialog||!dialog->isVisible());
    }
    void offlineHistoryAndUserDataAreIndependentOptIns_data(){
        QTest::addColumn<bool>("data");QTest::addColumn<bool>("history");
        for(bool data:{false,true})for(bool history:{false,true})
            QTest::newRow(qPrintable(QString("data-%1-history-%2").arg(data).arg(history)))<<data<<history;
    }
    void offlineHistoryAndUserDataAreIndependentOptIns(){
        QFETCH(bool,data);QFETCH(bool,history);QTemporaryDir root;
        QVERIFY(RuntimePaths::initialize(root.path(),false));const auto restore=qScopeGuard([&]{RuntimePaths::initialize(m_settings.path(),false);});
        QVERIFY(QDir(root.path()).mkpath("runtime"));
        QVERIFY(QDir(root.path()).mkpath("config/runtime/updates/version-history/snapshots"));
        QVERIFY(QDir(root.path()).mkpath("config/temp/images"));
        QVERIFY(QDir(root.path()).mkpath("config/runtime/updates/jobs"));
#ifdef Q_OS_WIN
        const auto program=QString("OfflineTest.exe");
#else
        const auto program=QString("OfflineTest");
#endif
        write(root.filePath(program),"launcher");write(root.filePath("runtime/update.manifest"),"manifest");write(root.filePath("runtime/update.signature"),"signature");
        write(root.filePath("config/settings.ini"),"user data");write(root.filePath("config/runtime/updates/version-history/snapshots/old.bin"),"history");
        write(root.filePath("config/runtime/updates/jobs/pending.bin"),"never export");write(root.filePath("config/temp/images/cache.bin"),"never export");
        QWidget host;host.resize(760,600);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));int finished=0;
        ArchiveFilesPage::exportOffline(&host,"OfflineTest",[&](const QString &){++finished;});
        auto *dialog=host.findChild<AppDialog *>();QVERIFY(dialog);
        auto *userData=dialog->findChild<QCheckBox *>("offlineExportIncludeConfig"),*versions=dialog->findChild<QCheckBox *>("offlineExportIncludeHistory");
        QVERIFY(userData);QVERIFY(versions);QVERIFY(!userData->isChecked());QVERIFY(!versions->isChecked());
        auto *group=dialog->findChild<QVBoxLayout *>("sharedDialogOptionGroup");QVERIFY(group);QCOMPARE(group->spacing(),0);
        QTRY_VERIFY(versions->isVisible());
        const auto gap=versions->mapTo(dialog,QPoint()).y()-userData->mapTo(dialog,QPoint(0,userData->height())).y();
        QVERIFY2(gap>=0&&gap<=Theme::dp(Theme::controlSpacing)/2,"Offline checkboxes must share the compact option-group spacing");
        userData->setChecked(data);versions->setChecked(history);
        const auto output=root.filePath("bundle.7z");dialog->findChild<QLineEdit *>("archiveOutputPath")->setText(output);
        dialog->accept();QTRY_COMPARE_WITH_TIMEOUT(finished,1,30000);
        FileArchive::Request request;request.operation=FileArchive::Operation::List;request.sources={output};
        const auto listed=FileArchive::perform(request);QCOMPARE(listed.status,FileArchive::Status::Success);QStringList entries;
        for(const auto &entry:listed.entries){entries.append(entry.path);QVERIFY(!entry.path.startsWith("config/runtime/updates/jobs"));QVERIFY(!entry.path.startsWith("config/temp"));}
        QCOMPARE(entries.contains("config/settings.ini"),data);
        QCOMPARE(entries.contains("config/runtime/updates/version-history/snapshots/old.bin"),history);
    }
    void creationExcludesUpdateWorkspacesButKeepsPortableUserData(){
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("config/runtime/updates/jobs"));QVERIFY(QDir(root.path()).mkpath("config/secure"));
        write(root.filePath("config/settings.ini"),"settings");write(root.filePath("config/secure/key"),"portable key");
        write(root.filePath("config/runtime/updates/jobs/temporary"),"not user data");
        FileArchive::Request request;request.operation=FileArchive::Operation::Create7z;request.sources={root.filePath("config")};request.destination=root.filePath("export.7z");
        request.excludedDirectories={root.filePath("config/runtime/updates")};request.progress=[](int){};
        const auto created=FileArchive::perform(request);QVERIFY2(created.status==FileArchive::Status::Success,qPrintable(created.message));
        request.operation=FileArchive::Operation::List;request.sources={request.destination};request.destination.clear();
        const auto listed=FileArchive::perform(request);QCOMPARE(listed.status,FileArchive::Status::Success);QStringList names;
        for(const auto &entry:listed.entries){names.append(entry.path);QVERIFY(!entry.path.startsWith("config/runtime/updates"));}
        QVERIFY(names.contains("config/settings.ini"));QVERIFY(names.contains("config/secure/key"));
    }
    void archiveScrollAreasUseTheProductionStyle(){
        QVERIFY(dynamic_cast<ScrollStyle *>(qApp->style()));
        FileTable table(static_cast<QAbstractItemModel *>(new FileModel(this)));table.show();
        QVERIFY(QTest::qWaitForWindowExposed(&table));
        QCOMPARE(table.style(),qApp->style());
        QCOMPARE(table.verticalScrollBar()->style(),qApp->style());
        auto *installed=qApp->style();QVERIFY(ScrollStyle::install());QCOMPARE(qApp->style(),installed);
        QVERIFY(table.findChild<QObject *>("sharedWheelScroll",Qt::FindDirectChildrenOnly));
        QCOMPARE(table.verticalScrollBar()->findChildren<QObject *>("sharedScrollMotion",Qt::FindDirectChildrenOnly).size(),1);
    }
    void createBrowseTestExtract_data(){
        QTest::addColumn<bool>("zip");QTest::addColumn<bool>("encrypted");
        for(bool zip:{false,true})for(bool encrypted:{false,true})QTest::newRow(zip?(encrypted?"zip-password":"zip"):(encrypted?"7z-password":"7z"))<<zip<<encrypted;
    }
    void createBrowseTestExtract(){
        QFETCH(bool,zip);QFETCH(bool,encrypted);QTemporaryDir temp;QVERIFY(temp.isValid());QDir root(temp.path());
        QVERIFY(root.mkdir("source folder"));write(root.filePath("source folder/hello world.txt"),"archive fixture");
        const auto archive=root.filePath(zip?"test.zip":"test.7z");
        FileArchive::Request request;request.operation=zip?FileArchive::Operation::CreateZip:FileArchive::Operation::Create7z;
        request.sources={root.filePath("source folder")};request.destination=archive;if(encrypted)request.password="fixture-pass";
        QList<int> progress;
        if(!zip)request.progress=[&progress](int percent){progress.append(percent);};
        auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        if(!zip){
            QVERIFY(progress.contains(96));
            QCOMPARE(progress.last(),100);
            request.progress={};
        }
        request.operation=FileArchive::Operation::List;request.sources={archive};request.destination.clear();
        result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        bool found=false;for(const auto &e:result.entries)if(e.path=="source folder/hello world.txt"){found=true;QCOMPARE(e.size,quint64(15));}QVERIFY(found);
        request.operation=FileArchive::Operation::Test;result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QCOMPARE(result.files,quint64(1));QCOMPARE(result.folders,quint64(1));QCOMPARE(result.bytes,quint64(15));QCOMPARE(result.packedBytes,quint64(QFileInfo(archive).size()));
        if(encrypted){request.password.clear();QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::PasswordRequired);request.password="fixture-pass";}
        QVERIFY(root.mkdir("target"));request.operation=FileArchive::Operation::Extract;request.destination=root.filePath("target");
        if(encrypted){
            request.password.clear();result=FileArchive::perform(request);QCOMPARE(result.status,FileArchive::Status::PasswordRequired);
            request.password="incorrect";result=FileArchive::perform(request);QCOMPARE(result.status,FileArchive::Status::WrongPassword);request.password="fixture-pass";
        }
        result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QCOMPARE(read(root.filePath("target/source folder/hello world.txt")),QByteArray("archive fixture"));
        write(root.filePath("target/source folder/hello world.txt"),"original");
        result=FileArchive::perform(request);QCOMPARE(result.status,FileArchive::Status::ConfirmOverwrite);
        QCOMPARE(read(root.filePath("target/source folder/hello world.txt")),QByteArray("original"));
        request.overwrite=true;result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QCOMPARE(read(root.filePath("target/source folder/hello world.txt")),QByteArray("archive fixture"));
        QCOMPARE(root.entryList({".crf-*"},QDir::Dirs|QDir::Hidden|QDir::NoDotAndDotDot).size(),0);
        const auto before=read(archive);request.operation=zip?FileArchive::Operation::CreateZip:FileArchive::Operation::Create7z;
        request.sources={root.filePath("source folder")};request.destination=archive;request.overwrite=false;
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::ConfirmOverwrite);QCOMPARE(read(archive),before);
        request.overwrite=true;QCOMPARE(FileArchive::perform(request,[]{return true;}).status,FileArchive::Status::Cancelled);QCOMPARE(read(archive),before);
    }
    void applicationOwnerPublishesOneResultAndRejectsEmptyWork(){
        QTemporaryDir temp;write(temp.filePath("one.txt"),"one");
        auto *owner=FileOperations::instance();QSignalSpy receipts(owner,&FileOperations::archiveFinished),fileReceipts(owner,&FileOperations::finished);
        FileArchive::Request request;QCOMPARE(owner->archive(request),quint64(0));
        request.operation=FileArchive::Operation::Create7z;request.sources={temp.filePath("one.txt")};request.destination=temp.filePath("one.7z");
        const auto id=owner->archive(request);QVERIFY(id);QTRY_COMPARE_WITH_TIMEOUT(receipts.count(),1,20000);
        QCOMPARE(receipts.first().first().toULongLong(),id);const auto result=qvariant_cast<FileArchive::Result>(receipts.first()[1]);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QCOMPARE(fileReceipts.count(),0);QCOMPARE(owner->pendingCount(),0);
    }
    void primaryArchiveActivationUsesTheSharedViewer_data(){
        QTest::addColumn<int>("mode");
        QTest::newRow("tree")<<int(FileBrowser::Mode::Tree);
        QTest::newRow("details")<<int(FileBrowser::Mode::Details);
        QTest::newRow("tiles")<<int(FileBrowser::Mode::Tiles);
    }
    void primaryArchiveActivationUsesTheSharedViewer(){
        QFETCH(int,mode);QTemporaryDir temp;write(temp.filePath("inside.txt"),"inside");
        FileArchive::Request request;request.operation=FileArchive::Operation::CreateZip;
        request.sources={temp.filePath("inside.txt")};request.destination=temp.filePath("fixture.zip");
        const auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        ArchiveExternalOpenReceiver external;QDesktopServices::setUrlHandler("file",&external,"receive");
        const auto restore=qScopeGuard([]{QDesktopServices::unsetUrlHandler("file");});
        FileBrowser::State state;state.directory=temp.path();state.mode=FileBrowser::Mode(mode);
        FilesPage host(nullptr,nullptr,true,FilesPage::Presentation::Browser,&state);host.resize(900,650);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *view=host.browser()->activeView();QModelIndex archive;
        const auto find=[&]{for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){const auto index=view->model()->index(row,0,view->rootIndex());if(index.data(FileModel::IdentityRole).toString()==request.destination){archive=index;return true;}}return false;};
        QTRY_VERIFY_WITH_TIMEOUT(find(),10000);view->doubleClicked(archive);
        const auto page=[]()->QWidget *{for(auto *window:QApplication::topLevelWidgets())if(auto *child=window->findChild<QWidget *>("archiveFilesPage"))return child;return nullptr;};
        QTRY_VERIFY_WITH_TIMEOUT(external.calls||page(),20000);QCOMPARE(external.calls,0);QVERIFY(page());
        QPointer<QWidget> content=page();content->window()->close();QTRY_VERIFY(content.isNull());
    }
    void archiveMenuUsesSharedViewerDialogsAndReclaimsThem(){
        QTemporaryDir temp;QVERIFY(QDir(temp.path()).mkdir("folder"));write(temp.filePath("folder/inside.txt"),"inside");
        FileArchive::Request request;request.operation=FileArchive::Operation::Create7z;request.sources={temp.filePath("folder")};request.destination=temp.filePath("fixture.7z");
        auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppMenu menu(&host);ArchiveFilesPage::addCommands(&menu,&host,{request.destination});
        auto *open=menu.findChild<QAction *>("archiveOpen");QVERIFY(open);open->trigger();
        const auto findPage=[]()->QWidget *{for(auto *window:QApplication::topLevelWidgets())if(auto *page=window->findChild<QWidget *>("archiveFilesPage"))return page;return nullptr;};
        QTRY_VERIFY_WITH_TIMEOUT(findPage(),20000);
        QPointer<QWidget> page=findPage();auto *table=page->findChild<QTreeView *>();QVERIFY2(dynamic_cast<FileTree *>(table),"Archives use the shared tree view by default");
        auto *browser=page->findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(page->findChild<QAction *>("browserFilterAction"));
        QVERIFY(dynamic_cast<Surface *>(page.data()));
        QCOMPARE(page->findChildren<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly).size(),1);
        QTRY_COMPARE_WITH_TIMEOUT(table->model()->rowCount(),1,20000);auto folder=table->model()->index(0,0);
        QCOMPARE(folder.data().toString(),QString("folder"));QVERIFY(folder.data(FileModel::FolderRole).toBool());
        QCOMPARE(table->model()->rowCount(folder),1);QCOMPARE(table->model()->index(0,0,folder).parent(),folder);
        QCOMPARE(table->editTriggers(),QAbstractItemView::NoEditTriggers);QCOMPARE(table->dragDropMode(),QAbstractItemView::DragOnly);QVERIFY(!table->acceptDrops());
        table->doubleClicked(folder);QCOMPARE(table->model()->rowCount(table->rootIndex()),1);QCOMPARE(table->model()->index(0,0,table->rootIndex()).data().toString(),QString("inside.txt"));
        page->findChild<QAction *>("browserUp")->trigger();QCOMPARE(table->model()->index(0,0,table->rootIndex()).data().toString(),QString("folder"));
        QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());QTRY_VERIFY(page.isNull());
        AppMenu createMenu(&host);ArchiveFilesPage::addCommands(&createMenu,&host,{temp.filePath("folder")});
        auto *create=createMenu.findChild<QAction *>("archiveCreate");QVERIFY(create);create->trigger();
        auto *dialog=host.findChild<AppDialog *>("sharedDialogOverlay");QVERIFY(dialog);
        auto *form=dialog->findChild<QWidget *>("archiveCreationForm");QVERIFY(form);
        auto *path=dynamic_cast<TextInput *>(form->findChild<QLineEdit *>("archiveOutputPath"));QVERIFY(path);path->setText(temp.filePath("from-form.7z"));
        for(auto *button:path->findChildren<QAbstractButton *>()){
            QVERIFY(button->text().isEmpty());QVERIFY(path->rect().contains(button->geometry()));
            QCOMPARE(path->width()-button->geometry().right()-1,button->y());
        }
        auto *password=dynamic_cast<TextInput *>(form->findChild<QLineEdit *>("archivePassword"));QVERIFY(password);password->setText("form-password");
        const bool previousTheme=Theme::dark;const auto restoreTheme=qScopeGuard([&]{Theme::setDark(previousTheme);});
        path->setText("x");password->setText("x");
        for(bool dark:{false,true}){
            Theme::setDark(dark);QCoreApplication::processEvents();
            const auto pathImage=path->grab().toImage(),passwordImage=password->grab().toImage();
            const auto sample=[](const QImage &image){return image.pixelColor(qRound(image.width()*.5),image.height()/2);};
            QCOMPARE(sample(pathImage).rgba(),sample(passwordImage).rgba());
            QCOMPARE(sample(pathImage).rgba(),Theme::inputFillColor().rgba());
        }
        path->setText(temp.filePath("from-form.7z"));password->setText("form-password");
        dialog->accept();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(temp.filePath("from-form.7z")),20000);
        QTRY_COMPARE(FileOperations::instance()->pendingCount(),0);
        request.operation=FileArchive::Operation::Test;request.sources={temp.filePath("from-form.7z")};request.password="form-password";
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Success);
        menu.findChild<QAction *>("archiveTest")->trigger();
        const auto findResult=[&]()->AppDialog *{for(auto *dialog:host.findChildren<AppDialog *>())if(dialog->property("archiveTestResult").toBool())return dialog;return nullptr;};
        QTRY_VERIFY_WITH_TIMEOUT(findResult(),20000);
        auto *testResult=findResult();QString visible;
        for(auto *label:testResult->findChildren<QLabel *>())visible+=label->text();
        QVERIFY(visible.contains(QString::fromUtf16(u"\u539f\u59cb\u5927\u5c0f")));
        QVERIFY(visible.contains(QString::fromUtf16(u"\u538b\u7f29\u5305\u5927\u5c0f")));
        QVERIFY(!visible.contains("Select archive"));testResult->close();
    }
    void plainAndMixedSelectionsExposeOnlyCompressionCommands(){
        QWidget host;
        const auto check=[&](QStringList paths,QSet<QString> directories,bool readable){
            AppMenu menu(&host);ArchiveFilesPage::addCommands(&menu,&host,paths,directories);
            for(const auto *name:{"archiveOpen","archiveExtract","archiveExtractHere","archiveExtractNamed","archiveTest"})
                QCOMPARE(menu.findChild<QAction *>(name)!=nullptr,readable);
            for(const auto *name:{"archiveCreate","archiveCreate7z","archiveCreateZip"})QVERIFY(menu.findChild<QAction *>(name));
        };
        check({"/missing/plain.txt"},{},false);check({"/missing/folder.zip"},{"/missing/folder.zip"},false);
        check({"/missing/one.ZIP"},{},true);check({"/missing/one.7z","/missing/two.zip"},{},true);
        check({"/missing/one.7z","/missing/plain.txt"},{},false);
    }
    void largeArchiveReusesVirtualRowsAcrossRepeatedWindows(){
        QTemporaryDir temp;mz_zip_archive zip{};QVERIFY(mz_zip_writer_init_heap(&zip,0,0));
        for(int i=0;i<10000;++i){const auto name=QString("item-%1.txt").arg(i).toUtf8();QVERIFY(mz_zip_writer_add_mem(&zip,name.constData(),"data",4,MZ_BEST_SPEED));}
        void *buffer=nullptr;size_t size=0;QVERIFY(mz_zip_writer_finalize_heap_archive(&zip,&buffer,&size));
        write(temp.filePath("large.zip"),QByteArray(static_cast<char *>(buffer),qsizetype(size)));mz_free(buffer);mz_zip_writer_end(&zip);
        QWidget host;host.resize(1000,700);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto findPage=[]()->QWidget *{for(auto *window:QApplication::topLevelWidgets())if(auto *page=window->findChild<QWidget *>("archiveFilesPage"))return page;return nullptr;};
        int firstWidgets=0;ThumbnailMemoryEvidence memory;memory.mark("before_view",-1);
        for(int cycle=0;cycle<4;++cycle){
            memory.mark("opening",cycle);
            ArchiveFilesPage::open(&host,temp.filePath("large.zip"));QTRY_VERIFY_WITH_TIMEOUT(findPage(),20000);
            QPointer<QWidget> page=findPage();auto *table=page->findChild<QTreeView *>();QVERIFY(dynamic_cast<FileTree *>(table));QTRY_COMPARE_WITH_TIMEOUT(table->model()->rowCount(),10000,20000);
            QCOMPARE(table->viewport()->findChildren<QWidget *>().size(),0);
            const auto widgets=page->findChildren<QWidget *>().size();if(!cycle)firstWidgets=widgets;else QCOMPARE(widgets,firstWidgets);
            memory.mark("displayed",cycle);
            table->scrollToBottom();QCoreApplication::processEvents();QCOMPARE(table->viewport()->findChildren<QWidget *>().size(),0);
            const auto evidence=qEnvironmentVariable("FRAME_ARCHIVE_EVIDENCE_DIR");
            if(!evidence.isEmpty()&&cycle<2){
                auto *bar=table->verticalScrollBar();QVERIFY(bar->isVisible());
                const auto local=QPointF(bar->rect().center());QEnterEvent enter(local,local,QPointF(bar->mapToGlobal(local.toPoint())));QApplication::sendEvent(bar,&enter);
                QTRY_VERIFY(bar->property("scrollExpansion").toReal()>.95);
                QVERIFY(QDir().mkpath(evidence));QVERIFY(page->grab().save(QDir(evidence).filePath(QString("archive-%1.png").arg(cycle))));
            }
            QVERIFY(ChildWindowHost::forOwner(&host)->closeChildren());QTRY_VERIFY(page.isNull());QTRY_COMPARE(FileOperations::instance()->pendingCount(),0);
            memory.mark("released",cycle);
            Theme::setDark(!Theme::dark);
        }
        qInfo("Archive virtual rows=10000 stable page widgets=%d across 4 cycles",firstWidgets);
        const auto evidence=qEnvironmentVariable("FRAME_ARCHIVE_EVIDENCE_DIR");
        if(!evidence.isEmpty())QVERIFY(memory.write(QDir(evidence).filePath("archive-memory.json")));
    }
    void unicodeAndLeadingDashSourcesAreLiteral(){
        QTemporaryDir temp;const auto name=QString::fromUtf16(u"-\u6587\u4ef6 with spaces.txt");write(temp.filePath(name),"unicode");write(temp.filePath("second.txt"),"second");
        FileArchive::Request request;request.operation=FileArchive::Operation::Create7z;request.sources={temp.filePath(name),temp.filePath("second.txt")};request.destination=temp.filePath("unicode.7z");
        auto result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        request.operation=FileArchive::Operation::Extract;request.sources={request.destination};request.destination=temp.filePath("new nested/destination");
        result=FileArchive::perform(request);QVERIFY2(result.status==FileArchive::Status::Success,qPrintable(result.message));
        QCOMPARE(read(QDir(request.destination).filePath(name)),QByteArray("unicode"));QCOMPARE(read(QDir(request.destination).filePath("second.txt")),QByteArray("second"));
    }
    void unsafeEntriesAreRejectedBeforeAnyTargetMutation_data(){
        QTest::addColumn<QStringList>("names");
        QTest::newRow("parent-traversal")<<QStringList{"../escape.txt"};
        QTest::newRow("absolute")<<QStringList{"/escape.txt"};
        QTest::newRow("duplicate")<<QStringList{"same.txt","same.txt"};
        QTest::newRow("file-parent")<<QStringList{"same","same/child.txt"};
    }
    void unsafeEntriesAreRejectedBeforeAnyTargetMutation(){
        QFETCH(QStringList,names);QTemporaryDir temp;
        mz_zip_archive zip{};QVERIFY(mz_zip_writer_init_heap(&zip,0,0));
        for(const auto &name:names){const auto stored=name.startsWith('/')?'x'+name.mid(1):name;QVERIFY(mz_zip_writer_add_mem(&zip,stored.toUtf8().constData(),"bad",3,MZ_BEST_SPEED));}
        void *buffer=nullptr;size_t size=0;QVERIFY(mz_zip_writer_finalize_heap_archive(&zip,&buffer,&size));
        QByteArray bytes(static_cast<char *>(buffer),qsizetype(size));mz_free(buffer);mz_zip_writer_end(&zip);
        if(names.size()==1&&names.first().startsWith('/'))bytes.replace('x'+names.first().mid(1).toUtf8(),names.first().toUtf8());
        write(temp.filePath("unsafe.zip"),bytes);
        QVERIFY(QDir(temp.path()).mkdir("target"));write(temp.filePath("target/keep.txt"),"keep");
        FileArchive::Request request;request.operation=FileArchive::Operation::Extract;request.sources={temp.filePath("unsafe.zip")};request.destination=temp.filePath("target");request.overwrite=true;
        QCOMPARE(FileArchive::perform(request).status,FileArchive::Status::Failed);
        QCOMPARE(QDir(request.destination).entryList(QDir::Files),QStringList{"keep.txt"});QCOMPARE(read(temp.filePath("target/keep.txt")),QByteArray("keep"));
        QVERIFY(!QFileInfo::exists(temp.filePath("escape.txt")));
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FileArchiveTest)
#include "file_archive_test.moc"
