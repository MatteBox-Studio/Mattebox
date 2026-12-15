#include "runtime/document_preview.h"
#include "runtime/mapped_raster.h"
#include "runtime/file_types.h"
#include "runtime/file_archive.h"
#include "runtime/file_locations.h"
#include "runtime/mime_classification_service.h"
#include "runtime/mime_batch_owner.h"
#include "ui/controls/file_document_preview.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/file_row_actions.h"
#include "ui/controls/markdown_view.h"
#include "ui/controls/action_button.h"
#include "ui/controls/surface.h"
#include "ui/controls/popup_surface.h"
#include "ui/controls/selection_band.h"
#include "ui/delegates/file_delegate.h"
#include "ui/controls/image_view.h"
#include "ui/controls/app_menu.h"
#include "ui/models/file_model.h"
#include "ui/models/local_files.h"
#include <QClipboard>
#include <QMimeData>
#include <QWheelEvent>
#include <QWindow>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <winioctl.h>
#endif
#include <QContextMenuEvent>
#include <QtTest>
#include <QFile>
#include <QTemporaryDir>
#include <QDir>
#include <QTextDocument>
#include <QAbstractTextDocumentLayout>
#include <QAbstractItemView>
#include <QTextCursor>
#include <QTextBlock>
#include <QScrollBar>
#include <QLabel>
#include <QPainter>
#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QVariantAnimation>
#include <QScopeGuard>
#include "runtime/process_stats_backend.h"
#include "runtime/runtime_paths.h"
#include "ui/windows/template_window.h"
#include "ui/windows/child_window_host.h"
#include "ui/windows/window_folder_tabs.h"
#include "ui/pages/files_page.h"
#include "ui/theme/theme.h"
#include "windowing/frameless_window.h"
#include "windowing/window_shadow_paint.h"
#include "miniz.h"

#ifndef Q_MOC_RUN
namespace {
using Members=QMap<QByteArray,QByteArray>;
bool zipFile(const QString &path,const QMap<QByteArray,QByteArray> &members){
    mz_zip_archive zip{};if(!mz_zip_writer_init_heap(&zip,0,0))return false;
    bool ok=true;for(auto it=members.begin();it!=members.end();++it)ok=ok&&mz_zip_writer_add_mem(&zip,it.key().constData(),it.value().constData(),size_t(it.value().size()),MZ_BEST_SPEED);
    void *bytes=nullptr;size_t size=0;ok=ok&&mz_zip_writer_finalize_heap_archive(&zip,&bytes,&size);
    QFile file(path);ok=ok&&file.open(QIODevice::WriteOnly)&&file.write(static_cast<const char *>(bytes),qint64(size))==qint64(size);
    mz_free(bytes);mz_zip_writer_end(&zip);return ok;
}
MarkdownView *previewText(FileBrowser &browser){return dynamic_cast<MarkdownView *>(browser.window()->findChild<QWidget *>("documentPreviewText"));}
bool denseOffice(const QString &path){
    QByteArray body="<w:document xmlns:w=\"urn:w\"><w:body><w:p>";
    for(int i=0;i<10000;++i)body+="<w:r><w:rPr><w:color w:val=\""+QByteArray(i%2?"2266cc":"cf321a")+"\"/></w:rPr><w:t>x</w:t></w:r>";
    body+="</w:p></w:body></w:document>";
    return zipFile(path,{{"word/document.xml",body},{"word/styles.xml","<w:styles xmlns:w=\"urn:w\"><w:docDefaults><w:rPrDefault><w:rPr><w:rFonts w:ascii=\"Calibri\"/><w:sz w:val=\"22\"/><w:b w:val=\"0\"/><w:i w:val=\"0\"/></w:rPr></w:rPrDefault></w:docDefaults></w:styles>"}});
}
}
#endif

class DocumentPreviewTests:public QObject {
    Q_OBJECT
private slots:
    void rowPreviewArrowUsesSharedPreview_data(){
        QTest::addColumn<int>("mode");
        QTest::newRow("details")<<int(FileBrowser::Mode::Details);
        QTest::newRow("tree")<<int(FileBrowser::Mode::Tree);
    }
    void rowPreviewArrowUsesSharedPreview(){
        QFETCH(int,mode);QTemporaryDir root;QVERIFY(root.isValid());
        const auto first=root.filePath("first.txt"),second=root.filePath("second.txt"),archive=root.filePath("sample.zip");
        for(const auto &path:{first,second}){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write(path==first?"first body":"second body");}
        QVERIFY(zipFile(archive,{{"folder/nested.txt","nested"},{"root.txt","root"}}));
        FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.setMode(static_cast<FileBrowser::Mode>(mode));
        auto *view=browser.activeView();QVERIFY(view);QTRY_VERIFY(view->model()->rowCount(view->rootIndex())>=3);
        auto *preview=browser.findChild<FileDocumentPreview *>("fileDocumentPreview");QVERIFY(preview);
        const auto indexFor=[&](const QString &path){
            const int column=view->property("fileNameColumn").toInt();
            for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){
                const auto index=view->model()->index(row,column,view->rootIndex());
                if(LocalFiles::pathIdentity(index.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(path))return index;
            }return QModelIndex();
        };
        const auto hover=[&](const QString &path){
            const auto index=indexFor(path);QVERIFY(index.isValid());
            const auto point=view->visualRect(index).center();
            QMouseEvent move(QEvent::MouseMove,point,view->viewport()->mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(view->viewport(),&move);
            QTRY_VERIFY(view->property("fileRowActionIdentity").toString()==path);
        };
        const auto button=[&]()->ActionButton *{
            for(auto *panel:view->viewport()->findChildren<QWidget *>("fileRowCommands"))if(panel->isVisible())
                return dynamic_cast<ActionButton *>(panel->findChild<QWidget *>("rowTogglePreviewButton"));
            return nullptr;
        };
        hover(first);QVERIFY(button());QCOMPARE(button()->glyph(),QString("chevron-left"));
        QTest::mouseClick(button(),Qt::LeftButton);QTRY_VERIFY(preview->expanded());
        QTRY_COMPARE(LocalFiles::pathIdentity(preview->displayedPath()),LocalFiles::pathIdentity(first));
        QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        hover(first);QVERIFY(button());QCOMPARE(button()->glyph(),QString("chevron-right"));
        QVERIFY(!preview->visibleBoundsFor(view->viewport()).intersects(button()->parentWidget()->geometry()));
        hover(second);QVERIFY(button());QCOMPARE(button()->glyph(),QString("chevron-left"));
        QTest::mouseClick(button(),Qt::LeftButton);QTRY_COMPARE(LocalFiles::pathIdentity(preview->displayedPath()),LocalFiles::pathIdentity(second));
        hover(second);QVERIFY(button());QCOMPARE(button()->glyph(),QString("chevron-right"));
        QTest::mouseClick(button(),Qt::LeftButton);QTRY_VERIFY(!preview->expanded());
        preview->setLocked(true);hover(first);QVERIFY(button());QTest::mouseClick(button(),Qt::LeftButton);
        QTRY_VERIFY(preview->expanded());QTRY_COMPARE(LocalFiles::pathIdentity(preview->displayedPath()),LocalFiles::pathIdentity(first));
        QVERIFY(preview->locked());hover(second);QVERIFY(button());QTest::mouseClick(button(),Qt::LeftButton);
        QTRY_COMPARE(LocalFiles::pathIdentity(preview->displayedPath()),LocalFiles::pathIdentity(second));QVERIFY(preview->locked());
        hover(archive);QVERIFY(button());QTest::mouseClick(button(),Qt::LeftButton);
        QTRY_COMPARE(LocalFiles::pathIdentity(preview->displayedPath()),LocalFiles::pathIdentity(archive));
        QTRY_VERIFY_WITH_TIMEOUT(previewText(browser)&&previewText(browser)->toPlainText().contains("|-- folder/\n"),20000);
        QVERIFY(previewText(browser)->toPlainText().contains("    |-- nested.txt\n"));
        QVERIFY(previewText(browser)->toPlainText().contains("|-- root.txt\n"));
        QVERIFY(!browser.findChild<QWidget *>("archiveFilesPage"));
        hover(first);QVERIFY(button());QTest::mouseClick(button(),Qt::LeftButton);
        QTRY_COMPARE(LocalFiles::pathIdentity(preview->displayedPath()),LocalFiles::pathIdentity(first));
        QTRY_COMPARE(previewText(browser)->toPlainText(),QString("first body"));
    }
    void switchingDocumentsStartsAtTheTop(){
        QTemporaryDir root;QVERIFY(root.isValid());const auto first=root.filePath("first.txt"),second=root.filePath("second.txt");
        for(const auto &path:{first,second}){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write(path==first?"FIRST\n":"SECOND\n");for(int i=0;i<150;++i)file.write("A long line of document content for scrolling.\n");}
        FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *preview=browser.findChild<FileDocumentPreview *>("fileDocumentPreview");QVERIFY(preview);
        preview->togglePath(first);QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().startsWith("FIRST"));
        auto *view=previewText(browser);QTRY_VERIFY(view->verticalScrollBar()->maximum()>0);view->verticalScrollBar()->setValue(view->verticalScrollBar()->maximum());QVERIFY(view->verticalScrollBar()->value()>0);
        preview->togglePath(second);QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().startsWith("SECOND"));QCOMPARE(previewText(browser)->verticalScrollBar()->value(),0);
    }
    void rowOpenCommandWaitsForHoverWithoutMovingSlots(){
        QTemporaryDir root;QVERIFY(root.isValid());
        const auto file=root.filePath("file.txt"),folder=root.filePath("folder"),archive=root.filePath("file.zip");
        {QFile out(file);QVERIFY(out.open(QIODevice::WriteOnly));out.write("text");}QVERIFY(QDir().mkpath(folder));
        QVERIFY(zipFile(archive,{{"nested.txt","text"}}));
        FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.setMode(FileBrowser::Mode::Tree);
        auto *view=browser.activeView();QVERIFY(view);QTRY_VERIFY(view->model()->rowCount(view->rootIndex())>=3);
        FileRowActions *rowActions=nullptr;for(auto *object:view->children())if(auto *actions=dynamic_cast<FileRowActions *>(object))rowActions=actions;
        QVERIFY(rowActions);rowActions->setOpenOnHover(false);QVERIFY(!view->property("fileRowOpenAction").toBool());
        rowActions->setOpenOnHover(true);QVERIFY(view->property("fileRowOpenAction").toBool());
        const auto indexFor=[&](const QString &path){
            const int column=view->property("fileNameColumn").toInt();
            for(int row=0;row<view->model()->rowCount(view->rootIndex());++row){
                const auto index=view->model()->index(row,column,view->rootIndex());
                if(LocalFiles::pathIdentity(index.data(FileModel::IdentityRole).toString())==LocalFiles::pathIdentity(path))return index;
            }return QModelIndex();
        };
        const auto hover=[&](const QModelIndex &index){
            const auto point=view->visualRect(index).center();
            QMouseEvent move(QEvent::MouseMove,point,view->viewport()->mapToGlobal(point),Qt::NoButton,Qt::NoButton,Qt::NoModifier);
            QApplication::sendEvent(view->viewport(),&move);
        };
        const auto panel=[&]()->QWidget *{for(auto *item:view->viewport()->findChildren<QWidget *>("fileRowCommands"))if(item->isVisible())return item;return nullptr;};
        const auto item=indexFor(file),directory=indexFor(folder);QVERIFY(item.isValid()&&directory.isValid());
        hover(item);QTRY_VERIFY(panel());const auto fileSlots=FileDelegate::nameSlots(view,item);
        QVERIFY(!fileSlots.expand.isEmpty()&&!fileSlots.open.isEmpty());
        QCOMPARE(fileSlots.expand.right()+1+Theme::dp(4),fileSlots.open.left());
        QVERIFY(!panel()->findChild<QAction *>("rowOpenInNewWindow"));
        QTest::qWait(300);hover(directory);QTRY_VERIFY(panel()&&panel()->findChild<QAction *>("rowToggleExpanded"));
        const auto folderSlots=FileDelegate::nameSlots(view,directory);
        QCOMPARE(folderSlots.expand.right()+1+Theme::dp(4),folderSlots.open.left());
        auto *folderArrow=panel()->findChild<QWidget *>("rowToggleExpandedButton");QVERIFY(folderArrow);
        const auto folderArrowPosition=folderArrow->mapTo(view->viewport(),QPoint());
        QTest::qWait(350);QVERIFY(!panel()->findChild<QAction *>("rowOpenInNewWindow"));
        QTRY_VERIFY_WITH_TIMEOUT(panel()&&panel()->findChild<QAction *>("rowOpenInNewWindow"),500);
        auto *open=dynamic_cast<ActionButton *>(panel()->findChild<QWidget *>("rowOpenInNewWindowButton"));QVERIFY(open);
        QTRY_COMPARE(open->presentationOpacity(),qreal(1));
        QCOMPARE(folderArrow->mapTo(view->viewport(),QPoint()),folderArrowPosition);
        hover(item);QTRY_VERIFY(panel()&&panel()->findChild<QAction *>("rowTogglePreview"));
        auto *fileArrow=panel()->findChild<QWidget *>("rowTogglePreviewButton");QVERIFY(fileArrow);
        const auto fileArrowPosition=fileArrow->mapTo(view->viewport(),QPoint());
        QVERIFY(!panel()->findChild<QAction *>("rowOpenInNewWindow"));
        QTRY_VERIFY_WITH_TIMEOUT(panel()&&panel()->findChild<QAction *>("rowOpenInNewWindow"),900);
        auto *fileOpen=dynamic_cast<ActionButton *>(panel()->findChild<QWidget *>("rowOpenInNewWindowButton"));QVERIFY(fileOpen);
        QTRY_COMPARE(fileOpen->presentationOpacity(),qreal(1));
        QCOMPARE(fileArrow->mapTo(view->viewport(),QPoint()),fileArrowPosition);
        const auto zipped=indexFor(archive);QVERIFY(zipped.isValid());hover(zipped);
        QTRY_VERIFY(panel()&&panel()->findChild<QAction *>("rowExtractNamed"));
        auto *archiveArrow=panel()->findChild<QWidget *>("rowTogglePreviewButton");QVERIFY(archiveArrow);
        const auto archivePosition=archiveArrow->mapTo(view->viewport(),QPoint());
        const auto archiveSlots=FileDelegate::nameSlots(view,zipped);
        QCOMPARE(archiveSlots.expand.right()+1+Theme::dp(4),archiveSlots.open.left());
        QTRY_VERIFY_WITH_TIMEOUT(panel()&&panel()->findChild<QAction *>("rowOpenInNewWindow"),900);
        auto *archiveOpen=dynamic_cast<ActionButton *>(panel()->findChild<QWidget *>("rowOpenInNewWindowButton"));QVERIFY(archiveOpen);
        QTRY_COMPARE(archiveOpen->presentationOpacity(),qreal(1));
        QCOMPARE(archiveArrow->mapTo(view->viewport(),QPoint()),archivePosition);
    }
    void sevenZipPreviewReusesArchiveHierarchy(){
        QTemporaryDir root,source;QVERIFY(root.isValid()&&source.isValid());
        QVERIFY(QDir().mkpath(source.filePath("folder")));
        {QFile out(source.filePath("folder/nested.txt"));QVERIFY(out.open(QIODevice::WriteOnly));out.write("nested");}
        FileArchive::Request request;request.operation=FileArchive::Operation::Create7z;
        request.sources={source.filePath("folder")};request.destination=root.filePath("sample.7z");
        const auto created=FileArchive::perform(request);QVERIFY2(created.status==FileArchive::Status::Success,qPrintable(created.message));
        FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *preview=browser.findChild<FileDocumentPreview *>("fileDocumentPreview");QVERIFY(preview);
        preview->togglePath(request.destination);
        QTRY_VERIFY(preview->expanded());
        QTRY_VERIFY_WITH_TIMEOUT(previewText(browser)&&previewText(browser)->toPlainText().contains("|-- folder/\n"),30000);
        QVERIFY(previewText(browser)->toPlainText().contains("    |-- nested.txt\n"));
        QVERIFY(!browser.findChild<QWidget *>("archiveFilesPage"));
        preview->setExpanded(false);QTRY_VERIFY(!previewText(browser));
    }
    void archiveTextPreviewUsesFolderFormatAndBoundedCancellation(){
        QTemporaryDir root;QVERIFY(root.isValid());const auto archive=root.filePath("hierarchy.zip");
        Members members{{"folder/nested.txt","content must not appear"},{"top.txt","body"}};
        for(int i=0;i<800;++i)members.insert(QString("wide/item-%1.txt").arg(i,4,10,QChar('0')).toUtf8(),"x");
        QVERIFY(zipFile(archive,members));
        int prefixes=0;
        auto result=DocumentPreview::read(archive,{},[&](DocumentPreview::Result prefix){
            ++prefixes;QVERIFY(!prefix.complete);QVERIFY(prefix.text.size()<DocumentPreview::CharacterLimit);
        },256);
        QVERIFY2(result.error.isEmpty(),qPrintable(result.error));
        QVERIFY(result.text.startsWith("hierarchy.zip/\n"));QVERIFY(result.text.contains("|-- folder/\n"));
        QVERIFY(result.text.contains("    |-- nested.txt\n"));QVERIFY(result.text.contains("|-- top.txt\n"));
        QVERIFY(!result.text.contains("content must not appear"));QVERIFY(result.truncated);
        QCOMPARE(result.text.size(),DocumentPreview::CharacterLimit);QCOMPARE(prefixes,1);
        auto cancel=std::make_shared<std::atomic_bool>(false);
        result=DocumentPreview::read(archive,cancel,[&](DocumentPreview::Result){cancel->store(true);},256);
        QVERIFY(cancel->load());QVERIFY(result.text.isEmpty());
    }
    void openingPreviewPresentsTextWhileClassificationIsBlocked(){
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QTRY_COMPARE(DocumentPreview::pendingRequests(),0);
        QTemporaryDir files,other;QVERIFY(files.isValid()&&other.isValid());
        const auto path=files.filePath("note.txt"),unknown=other.filePath("pending.crf_unknown_type");
        {QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("fresh preview text");}
        {QFile file(unknown);QVERIFY(file.open(QIODevice::WriteOnly));file.write("unrelated content");}
        FileBrowser browser;browser.resize(720,560);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(files.path()));
        QTRY_VERIFY_WITH_TIMEOUT(browser.localFiles()->isDirectoryLoaded(files.path()),10000);browser.selectIds({path});
        QTRY_COMPARE(browser.selectedIds(),QStringList{path});
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();auto *toggle=browser.window()->findChild<QAbstractButton *>("documentPreviewToggle");QVERIFY(preview&&toggle&&toggle->isVisible());
        auto *service=MimeClassificationService::instance();auto *batch=MimeBatchOwner::instance();QVERIFY(service&&batch);QTRY_COMPARE(batch->pendingCount(),0);service->invalidate();
        QObject pendingOwner;bool pendingDelivered=false;const auto cleanup=qScopeGuard([&]{DocumentPreview::cancel(&pendingOwner);service->invalidate();});
        DocumentPreview::request(&pendingOwner,unknown,[&](DocumentPreview::Result){pendingDelivered=true;});
        QCOMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),1);
        // Hold the queued MIME dispatch without blocking the GUI event loop.
        // This test owns the idle service and cancels its request on exit.
        QCoreApplication::removePostedEvents(service,QEvent::MetaCall);QCOMPARE(batch->pendingCount(),0);
        QTest::mouseClick(toggle,Qt::LeftButton);QVERIFY(preview->expanded());
        QTRY_VERIFY_WITH_TIMEOUT(previewText(browser)&&previewText(browser)->toPlainText()==QString("fresh preview text"),5000);
        QCOMPARE(batch->pendingCount(),0);QCOMPARE(DocumentPreview::pendingRequests(),1);QVERIFY(!pendingDelivered);
    }
    void knownNonMediaPreviewBypassesPendingClassification(){
        QTemporaryDir files;QVERIFY(files.isValid());
        const auto unknown=files.filePath("pending.crf_unknown_type");QFile unknownFile(unknown);QVERIFY(unknownFile.open(QIODevice::WriteOnly));unknownFile.write("plain unknown content");unknownFile.close();
        for(const auto &name:QStringList{"note.txt","guide.md","source.cpp","settings.json","report.docx"}){
            QTRY_COMPARE(DocumentPreview::activeRequests(),0);QTRY_COMPARE(DocumentPreview::pendingRequests(),0);
            const auto path=files.filePath(name);
            if(name.endsWith(".docx"))QVERIFY(zipFile(path,{{"word/document.xml","<w:document xmlns:w=\"urn:w\"><w:body><w:p><w:r><w:t>preview content</w:t></w:r></w:p></w:body></w:document>"}}));
            else {QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("preview content");file.close();}
            MimeClassificationService::instance()->invalidate();QObject classificationOwner,previewOwner;bool unexpected=false,received=false;DocumentPreview::Result result;
            DocumentPreview::request(&classificationOwner,unknown,[&](DocumentPreview::Result){unexpected=true;});
            QCOMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),1);
            DocumentPreview::request(&previewOwner,path,[&](DocumentPreview::Result value){result=std::move(value);received=true;});
            QCOMPARE(DocumentPreview::activeRequests(),1);QCOMPARE(DocumentPreview::pendingRequests(),1);
            DocumentPreview::cancel(&classificationOwner);QTRY_VERIFY_WITH_TIMEOUT(received,15000);QVERIFY(!unexpected);QVERIFY2(result.error.isEmpty(),qPrintable(result.error));QVERIFY(result.text.contains("preview content"));
        }
    }
    void previewCancellationDoesNotBlockAnotherOwner(){
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QTRY_COMPARE(DocumentPreview::pendingRequests(),0);
        QTemporaryDir files;QVERIFY(files.isValid());
        const auto unknown=files.filePath("pending.crf_unknown_type"),first=files.filePath("first.txt"),second=files.filePath("second.md");
        for(const auto &path:{unknown,first,second}){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write("independent content");file.close();}
        MimeClassificationService::instance()->invalidate();QWidget firstWindow,secondWindow;QObject pendingOwner;bool cancelledDelivered=false,secondDelivered=false,unknownDelivered=false;DocumentPreview::Result secondResult;
        DocumentPreview::request(&pendingOwner,unknown,[&](DocumentPreview::Result){unknownDelivered=true;});
        QCOMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),1);
        DocumentPreview::request(&firstWindow,first,[&](DocumentPreview::Result){cancelledDelivered=true;});
        DocumentPreview::request(&secondWindow,second,[&](DocumentPreview::Result value){secondResult=std::move(value);secondDelivered=true;});
        QCOMPARE(DocumentPreview::activeRequests(),2);QCOMPARE(DocumentPreview::pendingRequests(),1);
        DocumentPreview::cancel(&firstWindow);DocumentPreview::cancel(&pendingOwner);
        QTRY_VERIFY_WITH_TIMEOUT(secondDelivered,15000);QVERIFY(!cancelledDelivered);QVERIFY(!unknownDelivered);QVERIFY2(secondResult.error.isEmpty(),qPrintable(secondResult.error));QCOMPARE(secondResult.text,QString("independent content"));
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
    }
    void imageAndUnknownPreviewKeepTheirClassification(){
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QTRY_COMPARE(DocumentPreview::pendingRequests(),0);
        QTemporaryDir files;QVERIFY(files.isValid());const auto imagePath=files.filePath("sample.png"),unknown=files.filePath("sample.crf_unknown_type");
        QImage image(4,4,QImage::Format_ARGB32);image.fill(Qt::red);QVERIFY(image.save(imagePath));QFile textFile(unknown);QVERIFY(textFile.open(QIODevice::WriteOnly));textFile.write("unknown text content");textFile.close();
        MimeClassificationService::instance()->invalidate();QObject imageOwner,unknownOwner;bool imageReady=false,unknownReady=false;DocumentPreview::Result imageResult,unknownResult;
        DocumentPreview::request(&unknownOwner,unknown,[&](DocumentPreview::Result result){unknownResult=std::move(result);unknownReady=true;});
        QCOMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),1);
        DocumentPreview::request(&imageOwner,imagePath,[&](DocumentPreview::Result result){imageResult=std::move(result);imageReady=true;});
        QCOMPARE(DocumentPreview::activeRequests(),1);QCOMPARE(DocumentPreview::pendingRequests(),1);
        QTRY_VERIFY_WITH_TIMEOUT(imageReady,30000);QVERIFY2(imageResult.error.isEmpty(),qPrintable(imageResult.error));QVERIFY(!imageResult.image.isNull());
        QTRY_VERIFY_WITH_TIMEOUT(unknownReady,30000);QVERIFY2(unknownResult.error.isEmpty(),qPrintable(unknownResult.error));QCOMPARE(unknownResult.text,QString("unknown text content"));
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
    }
    void nativeRegionFocusKeepsCompletedDetailUntilReplacement(){
        ImageView view;view.resize(100,100);QImage overview(100,100,QImage::Format_ARGB32);overview.fill(Qt::black);
        QImage completed(80,80,QImage::Format_ARGB32);completed.fill(Qt::red);
        QImage focus(20,20,QImage::Format_ARGB32);focus.fill(Qt::green);
        view.setImage(overview,{},QSize(100,100));view.setRegionImage(completed,QRect(10,10,80,80));
        view.setRegionImage(focus,QRect(40,40,20,20),true);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        const auto pixel=[&](const QImage &frame,int x,int y){const auto bounds=view.imageRect();const auto point=(bounds.topLeft()+QPointF(x*bounds.width()/100.,y*bounds.height()/100.))*frame.devicePixelRatio();return frame.pixelColor(qRound(point.x()),qRound(point.y()));};
        const auto painted=view.grab().toImage();QCOMPARE(pixel(painted,20,80),QColor(Qt::red));QCOMPARE(pixel(painted,50,50),QColor(Qt::green));
        QImage next(50,80,QImage::Format_ARGB32);next.fill(Qt::blue);view.setRegionImage(next,QRect(50,10,50,80));
        const auto replaced=view.grab().toImage();QCOMPARE(pixel(replaced,20,80),QColor(Qt::red));QCOMPARE(pixel(replaced,70,80),QColor(Qt::blue));
    }
    void nativeZoomDisplaysVisibleRegionAndRetiresIt(){
        const auto initialPreviewBytes=MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview);
        QTemporaryDir root;const auto path=root.filePath("zoom.hdr");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 512 +X 1024\n");
        const QByteArray row=QByteArray::fromHex("20408080").repeated(1024);
        for(int y=0;y<512;++y)QCOMPARE(file.write(row),qint64(row.size()));file.close();
        QWidget constructionHost;Surface host(Surface::Kind::Settings);host.resize(900,750);
        FileBrowser browser(nullptr,&constructionHost);browser.setParent(&host);browser.setGeometry(host.rect());host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.selectIds({path});
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setExpanded(true);
        const auto image=[&]{return dynamic_cast<ImageView *>(browser.window()->findChild<QWidget *>("documentPreviewImage"));};
        QTRY_VERIFY(image()&&!image()->image().isNull());
        for(int i=0;i<8;++i){const auto pos=image()->rect().center();QWheelEvent wheel(pos,image()->mapToGlobal(pos),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(image(),&wheel);}
        const auto origin=image()->rect().center();
        QTest::mousePress(image(),Qt::LeftButton,Qt::NoModifier,origin);
        for(int i=0;i<50;++i){const QPoint point=origin+QPoint(i%2?80:-80,0);QMouseEvent move(QEvent::MouseMove,point,image()->mapToGlobal(point),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(image(),&move);QTest::qWait(30);QVERIFY(DocumentPreview::activeRequests()<=1);QVERIFY(DocumentPreview::pendingRequests()<=1);}
        QTest::mouseRelease(image(),Qt::LeftButton,Qt::NoModifier,origin);
        QTRY_VERIFY_WITH_TIMEOUT(image()&&!image()->regionImage().isNull(),15000);QTRY_COMPARE_WITH_TIMEOUT(DocumentPreview::activeRequests(),0,15000);
        QVERIFY(MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview)>initialPreviewBytes);
        QVERIFY(image()->regionSource().width()<1024);QVERIFY(image()->regionImage().sizeInBytes()<1024*512*4);
        const int firstWidth=image()->regionSource().width();
        for(int i=0;i<3;++i){const auto pos=image()->rect().center();QWheelEvent wheel(pos,image()->mapToGlobal(pos),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(image(),&wheel);}
        QTRY_VERIFY_WITH_TIMEOUT(image()->regionSource().width()<firstWidth,15000);QTRY_COMPARE_WITH_TIMEOUT(DocumentPreview::activeRequests(),0,15000);
        QPointer<ImageView> retired=image();preview->setExpanded(false);QTRY_VERIFY(!retired);QTRY_COMPARE(DocumentPreview::activeRequests(),0);
        QCOMPARE(MappedRaster::liveBytes(MappedRaster::Domain::ImagePreview),initialPreviewBytes);
    }
    void nativeImageRegionTravelsThroughTheExistingHelper(){
        QTemporaryDir root;const auto path=root.filePath("region.hdr");QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));file.write("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 128 +X 320\n");
        for(int y=0;y<128;++y)for(int x=0;x<320;++x){file.putChar(char(8+x%200));file.putChar(char(16+y));file.putChar(char(32));file.putChar(char(128));}file.close();
        QObject owner;DocumentPreview::Result result;bool ready=false;
        DocumentPreview::request(&owner,path,[&](DocumentPreview::Result value){result=std::move(value);ready=true;},256,256,QRect(73,29,113,57));
        QTRY_VERIFY_WITH_TIMEOUT(ready,10000);QVERIFY2(result.error.isEmpty(),qPrintable(result.error));
        QCOMPARE(result.sourceSize,QSize(320,128));QCOMPARE(result.image.size(),QSize(113,57));
        QVERIFY(result.image.pixelColor(0,0)!=result.image.pixelColor(100,40));
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);
        bool first=false,latest=false;
        DocumentPreview::request(&owner,path,[&](DocumentPreview::Result value){first=!value.image.isNull();},256,256,QRect(10,10,60,60),true);
        DocumentPreview::request(&owner,path,[&](DocumentPreview::Result value){latest=!value.image.isNull()&&value.image.size()==QSize(50,50);},256,256,QRect(20,20,50,50),true);
        QTRY_VERIFY_WITH_TIMEOUT(first&&latest,10000);QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
    }
    void largePngUsesTheSharedVisibleRegionPipeline(){
        QTemporaryDir root;QImage source(1200,2400,QImage::Format_ARGB32_Premultiplied);
        for(int y=0;y<source.height();++y){auto *pixels=reinterpret_cast<QRgb *>(source.scanLine(y));for(int x=0;x<source.width();++x)pixels[x]=qRgba(x%256,y%256,(x+y)%256,128+(x%128));}
        const auto path=root.filePath("large.png");QVERIFY(source.save(path));source={};
        QObject owner;DocumentPreview::Result result;bool ready=false;const QRect region(700,1300,300,500);
        DocumentPreview::request(&owner,path,[&](DocumentPreview::Result value){result=std::move(value);ready=true;},256,333,region);
        QTRY_VERIFY_WITH_TIMEOUT(ready,10000);QVERIFY2(result.error.isEmpty(),qPrintable(result.error));
        QCOMPARE(result.sourceSize,QSize(1200,2400));QCOMPARE(result.image.size(),region.size().scaled(333,333,Qt::KeepAspectRatio));
        QVERIFY(result.image.pixelColor(0,0)!=result.image.pixelColor(result.image.width()-1,result.image.height()-1));
        QVERIFY(result.image.sizeInBytes()<qint64(300)*500*4);QTRY_COMPARE(DocumentPreview::activeRequests(),0);
    }
    void largePngFallbackKeepsTheRealSourceDimensions(){
        QTemporaryDir root;const QSize sourceSize(4097,4097);
        QImage source(sourceSize,QImage::Format_RGB32);source.fill(QColor(26,91,173));
        const auto path=root.filePath("fallback-large.png");QVERIFY(source.save(path));source={};
        QObject owner;DocumentPreview::Result result;bool ready=false;
        DocumentPreview::request(&owner,path,[&](DocumentPreview::Result value){result=std::move(value);ready=true;},256,256);
        QTRY_VERIFY_WITH_TIMEOUT(ready,15000);QVERIFY2(result.error.isEmpty(),qPrintable(result.error));
        QVERIFY(!result.image.isNull());QVERIFY(qMax(result.image.width(),result.image.height())<=256);
        QCOMPARE(result.image.pixelColor(result.image.rect().center()),QColor(26,91,173));
        QCOMPARE(result.sourceSize,sourceSize);QTRY_COMPARE(DocumentPreview::activeRequests(),0);
    }
    void largeJpegUsesTheSharedVisibleRegionPipeline(){
        QTemporaryDir root;QImage source(1600,2400,QImage::Format_RGB32);
        for(int y=0;y<source.height();++y){auto *pixels=reinterpret_cast<QRgb *>(source.scanLine(y));for(int x=0;x<source.width();++x)pixels[x]=qRgb(x%256,y%256,(x+y)%256);}
        const auto path=root.filePath("large.jpg");QVERIFY(source.save(path,"JPEG",92));source={};
        QObject owner;DocumentPreview::Result result;bool ready=false;const QRect region(900,1200,400,600);
        DocumentPreview::request(&owner,path,[&](DocumentPreview::Result value){result=std::move(value);ready=true;},256,360,region);
        QTRY_VERIFY_WITH_TIMEOUT(ready,10000);QVERIFY2(result.error.isEmpty(),qPrintable(result.error));
        QCOMPARE(result.sourceSize,QSize(1600,2400));QCOMPARE(result.image.size(),region.size().scaled(360,360,Qt::KeepAspectRatio));
        QVERIFY(result.image.pixelColor(0,0)!=result.image.pixelColor(result.image.width()-1,result.image.height()-1));
        QVERIFY(result.image.sizeInBytes()<qint64(region.width())*region.height()*4);QTRY_COMPARE(DocumentPreview::activeRequests(),0);
    }
    void hidingAHostRetiresTheSiblingPreviewAfterHideDispatch(){
        QTemporaryDir root;QFile file(root.filePath("note.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("preview");file.close();
        TemplateWindow host;host.resize(900,650);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));auto *browser=host.findChild<FileBrowser *>();QVERIFY(browser);
        QVERIFY(browser->navigate(root.path()));QTRY_VERIFY(browser->settleRestoration());browser->selectIds({file.fileName()});
        auto *preview=host.findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setExpanded(true);QTRY_VERIFY(previewText(*browser));
        for(int cycle=0;cycle<20;++cycle){
            QPointer<QWidget> surface=host.findChild<QWidget *>("documentPreviewSurface");QVERIFY(surface);QVERIFY(!browser->isAncestorOf(surface));
            host.hide();QVERIFY(surface);QVERIFY(!surface->isVisible());host.show();
            QCOMPARE(host.findChildren<QWidget *>("documentPreviewSurface").size(),1);
            QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);QVERIFY(surface.isNull());
            QVERIFY(QTest::qWaitForWindowExposed(&host));QTRY_VERIFY(previewText(*browser));
        }
    }
    void focusedPreviewCopyDoesNotInvokeFileCopy(){
        QTemporaryDir root;QFile file(root.filePath("note.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("preview selected words");file.close();
        FilesPage page(nullptr,nullptr,true);page.resize(900,750);page.show();QVERIFY(QTest::qWaitForWindowExposed(&page));auto *browser=page.browser();
        QVERIFY(browser->navigate(root.path()));QTRY_VERIFY(browser->settleRestoration());browser->selectIds({file.fileName()});
        auto *preview=page.findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setExpanded(true);QTRY_VERIFY(previewText(*browser));auto *view=previewText(*browser);
        QTRY_COMPARE(view->toPlainText(),QString("preview selected words"));QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->viewport()->rect().center());
        QTextCursor cursor(view->document());cursor.setPosition(0);cursor.setPosition(7,QTextCursor::KeepAnchor);view->setTextCursor(cursor);QVERIFY(view->hasFocus());
        QApplication::clipboard()->setText("before");QTest::keyClick(view,Qt::Key_C,Qt::ControlModifier);QCOMPARE(QApplication::clipboard()->text(),QString("preview"));
        browser->activeView()->setFocus();QTest::keyClick(browser->activeView(),Qt::Key_C,Qt::ControlModifier);
        QVERIFY(QApplication::clipboard()->mimeData()->hasUrls());QCOMPARE(QApplication::clipboard()->mimeData()->urls().first().toLocalFile(),file.fileName());
    }
    void nightStrengthChangesCompositedPixelsWithoutChangingBounds(){
        const bool dark=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(dark);});Theme::setDark(true);
        const auto render=[](qreal strength){QImage image(180,140,QImage::Format_ARGB32_Premultiplied);image.fill(Qt::transparent);QPainter painter(&image);WindowShadowPaint::paint(painter,image.rect(),Theme::surfaceShadowInset(),Theme::surfaceRadius(),WindowShadowPaint::Profile::Surface,strength);return image;};
        const auto normal=render(1),enhanced=render(2.2);QVERIFY(normal.save(QCoreApplication::applicationDirPath()+"/surface-shadow-night-1.0.png"));
        for(const auto strength:{1.5,1.8,2.2})QVERIFY(render(strength).save(QCoreApplication::applicationDirPath()+QString("/surface-shadow-night-%1.png").arg(strength)));
        quint64 normalAlpha=0,enhancedAlpha=0;QRect normalBounds,enhancedBounds;
        for(int y=0;y<normal.height();++y)for(int x=0;x<normal.width();++x){const int a=qAlpha(normal.pixel(x,y)),b=qAlpha(enhanced.pixel(x,y));normalAlpha+=a;enhancedAlpha+=b;if(a)normalBounds|=QRect(x,y,1,1);if(b)enhancedBounds|=QRect(x,y,1,1);}
        QVERIFY(normalAlpha>0);QCOMPARE(enhancedBounds,normalBounds);QVERIFY(enhancedAlpha>normalAlpha*19/10);
    }
    void failedReplacementKeepsPresentedContentAndExplainsUnavailableSource(){
        QTemporaryDir root;const auto first=root.filePath("first.txt"),second=root.filePath("second.txt");
        for(const auto &path:{first,second}){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write(path==first?"first body":"second body");}
        FileBrowser browser;browser.resize(720,560);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        browser.selectIds({first});auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setExpanded(true);QTRY_VERIFY(previewText(browser));QTRY_COMPARE(previewText(browser)->toPlainText(),QString("first body"));
        preview->setLocked(true);browser.selectIds({second});QVERIFY(QFile::remove(second));preview->setLocked(false);
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(previewText(browser)->toPlainText(),QString("first body"));
        auto *toast=browser.window()->findChild<QWidget *>("sharedToastSurface");QTRY_VERIFY(toast&&toast->isVisible());
        QCOMPARE(toast->findChild<QLabel *>("sharedToastText")->text(),FileLocations::readFailureMessage(second));
        const auto missing=DocumentPreview::read(second,{});QVERIFY(missing.sourceUnavailable);QVERIFY(!missing.error.isEmpty());
    }
    void richDocumentPreviewRespectsThemeAndWheelZoom_data(){QTest::addColumn<QString>("suffix");QTest::newRow("docx")<<QString("docx");QTest::newRow("odt")<<QString("odt");}
    void richDocumentPreviewRespectsThemeAndWheelZoom(){
        QFETCH(QString,suffix);
        const bool oldDark=Theme::dark;const auto restore=qScopeGuard([&]{Theme::setDark(oldDark);});Theme::setDark(true);
        QTemporaryDir root;const auto path=root.filePath("colored."+suffix);
        QVERIFY(QDir(root.path()).mkdir("folder"));
        const auto folder=root.filePath("folder"),plain=root.filePath("folder/plain.txt");
        QFile plainFile(plain);QVERIFY(plainFile.open(QIODevice::WriteOnly));QCOMPARE(plainFile.write("Plain body"),qint64(10));plainFile.close();
        if(suffix=="docx")QVERIFY(zipFile(path,{{"word/document.xml","<w:document xmlns:w=\"urn:w\"><w:body><w:p><w:r><w:rPr><w:color w:val=\"000000\"/><w:sz w:val=\"24\"/></w:rPr><w:t>Readable</w:t></w:r></w:p></w:body></w:document>"}}));
#ifndef Q_MOC_RUN
        else QVERIFY(zipFile(path,{{"content.xml",R"(<office:document-content xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0" xmlns:text="urn:oasis:names:tc:opendocument:xmlns:text:1.0" xmlns:style="urn:oasis:names:tc:opendocument:xmlns:style:1.0" xmlns:fo="urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0"><office:automatic-styles><style:style style:name="Dark"><style:text-properties fo:color="#000000" fo:font-size="12pt"/></style:style></office:automatic-styles><office:body><office:text><text:p><text:span text:style-name="Dark">Readable</text:span></text:p></office:text></office:body></office:document-content>)"}}));
#endif
        FileBrowser browser;browser.resize(700,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setExpanded(true);QTRY_VERIFY(previewText(browser));
        browser.selectIds({path});auto *view=previewText(browser);QTRY_COMPARE(view->toPlainText(),QString("Readable"));
        const auto firstFormat=[&]{QTextCursor cursor(view->document());cursor.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);return cursor.charFormat();};
        QVERIFY(qGray(firstFormat().foreground().color().rgb())>100);const auto before=firstFormat().fontPointSize();QVERIFY(before>0);
        QTextCursor selection(view->document());selection.setPosition(0);selection.setPosition(4,QTextCursor::KeepAnchor);view->setTextCursor(selection);
        const auto point=view->viewport()->rect().center();QWheelEvent wheel(point,view->viewport()->mapToGlobal(point),QPoint(),QPoint(0,120),Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(view->viewport(),&wheel);QVERIFY(firstFormat().fontPointSize()>before);QCOMPARE(view->textCursor().selectedText(),QString("Read"));
        Theme::setDark(false);QVERIFY(qGray(firstFormat().foreground().color().rgb())<100);
        Theme::setDark(true);view->setPreviewHtml("<span style=\"color:#000000;background-color:#ffffff;font-size:12pt\">Contrast</span>");
        QCOMPARE(firstFormat().foreground().color(),QColor(Qt::black));QVERIFY(firstFormat().fontPointSize()>before);
        const auto zoomFont=view->document()->defaultFont();
        QVERIFY(firstFormat().hasProperty(QTextFormat::BackgroundBrush));
        browser.selectIds({folder});
        QTRY_VERIFY(view->toPlainText().contains("plain.txt"));
        const auto checkPlain=[&]{
            QCOMPARE(view->textZoomSteps(),1);
            QCOMPARE(view->document()->defaultFont(),zoomFont);
            for(auto block=view->document()->begin();block.isValid();block=block.next()){
                for(auto it=block.begin();!it.atEnd();++it){
                    const auto format=it.fragment().charFormat();
                    QVERIFY(!format.hasProperty(QTextFormat::ForegroundBrush));
                    QVERIFY(!format.hasProperty(QTextFormat::BackgroundBrush));
                    QVERIFY(!format.hasProperty(QTextFormat::FontPointSize));
                }
            }
        };
        checkPlain();
        QVERIFY(browser.navigate(folder));QTRY_VERIFY(browser.settleRestoration());
        browser.selectIds({plain});QTRY_COMPARE(view->toPlainText(),QString("Plain body"));checkPlain();
        QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        browser.selectIds({path});QTRY_COMPARE(view->toPlainText(),QString("Readable"));
        QVERIFY(firstFormat().hasProperty(QTextFormat::ForegroundBrush));
        QVERIFY(firstFormat().fontPointSize()>before);
    }
    void placeholderAndLoadingUseBodyFontAndPreviewWheelZoom(){
        const int scale=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(scale);});Theme::setScalePercent(100);
        const auto placement=RuntimePaths::userData("fileBrowser/documentPreviewPlacement");const auto placementRestore=qScopeGuard([&]{RuntimePaths::setUserData("fileBrowser/documentPreviewPlacement",placement.isValid()?placement:QVariantMap{});});QVERIFY(RuntimePaths::setUserData("fileBrowser/documentPreviewPlacement",QVariantMap{{"right",true}}));
        QTemporaryDir root;QFile file(root.filePath("note.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("one two three four five");file.close();
        FileBrowser browser;browser.resize(700,600);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);QVERIFY(preview->rightDocked());preview->setExpanded(true);QTRY_VERIFY(previewText(browser));
        auto *view=previewText(browser);QCOMPARE(view->font(),view->document()->defaultFont());QCOMPARE(QFontMetrics(view->font()).height(),QFontMetrics(view->document()->defaultFont()).height());
        browser.selectIds({file.fileName()});QTRY_COMPARE(view->toPlainText(),QString("one two three four five"));
        const qreal before=view->document()->firstBlock().layout()->boundingRect().height();
        const auto wheel=[&](Qt::KeyboardModifiers modifiers){QWheelEvent event(view->viewport()->rect().center(),view->viewport()->mapToGlobal(view->viewport()->rect().center()),QPoint(),QPoint(0,120),Qt::NoButton,modifiers,Qt::NoScrollPhase,false);QApplication::sendEvent(view->viewport(),&event);};
        const int interfaceScale=Theme::scalePercent();auto *lock=browser.window()->findChild<QWidget *>("documentPreviewLock"),*close=browser.window()->findChild<QWidget *>("documentPreviewClose");QVERIFY(lock&&close);const auto lockGeometry=lock->geometry(),closeGeometry=close->geometry();
        wheel(Qt::ControlModifier);QCOMPARE(view->textZoomSteps(),1);QCOMPARE(Theme::scalePercent(),interfaceScale);QCOMPARE(lock->geometry(),lockGeometry);QCOMPARE(close->geometry(),closeGeometry);QVERIFY(view->document()->firstBlock().layout()->boundingRect().height()>before);
        const auto global=view->viewport()->mapToGlobal(view->viewport()->rect().center());QWheelEvent scrollAreaWheel(view->mapFromGlobal(global),global,QPoint(),QPoint(0,120),Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(view,&scrollAreaWheel);QCOMPARE(view->textZoomSteps(),2);QCOMPARE(Theme::scalePercent(),interfaceScale);
        QWheelEvent pixelWheel(view->viewport()->mapFromGlobal(global),global,QPoint(0,40),QPoint(),Qt::NoButton,Qt::ControlModifier,Qt::ScrollUpdate,false);
        QApplication::sendEvent(view->viewport(),&pixelWheel);QCOMPARE(view->textZoomSteps(),3);QCOMPARE(Theme::scalePercent(),interfaceScale);
        QWheelEvent combinedWheel(view->viewport()->mapFromGlobal(global),global,QPoint(0,2),QPoint(0,120),Qt::NoButton,Qt::ControlModifier,Qt::ScrollUpdate,false);
        QApplication::sendEvent(view->viewport(),&combinedWheel);QCOMPARE(view->textZoomSteps(),4);QCOMPARE(Theme::scalePercent(),interfaceScale);
        QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        const auto settled=view->viewport()->mapToGlobal(view->viewport()->rect().center());
        QWheelEvent nativeWheel(browser.window()->windowHandle()->mapFromGlobal(settled),settled,QPoint(),QPoint(0,120),Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(browser.window()->windowHandle(),&nativeWheel);QCOMPARE(view->textZoomSteps(),5);QCOMPARE(Theme::scalePercent(),interfaceScale);
        wheel(Qt::NoModifier);QCOMPARE(view->textZoomSteps(),5);
        Theme::setScalePercent(125);QCOMPARE(view->textZoomSteps(),5);QVERIFY(view->document()->firstBlock().layout()->boundingRect().height()>before);
        preview->setExpanded(false);QTRY_VERIFY(!previewText(browser));preview->setExpanded(true);QTRY_VERIFY(previewText(browser));QCOMPARE(previewText(browser)->textZoomSteps(),0);
    }
    void mainWindowRemembersPlacementWhileIndependentWindowKeepsRightDefault(){
        const auto key="fileBrowser/documentPreviewPlacement";const auto previous=RuntimePaths::userData(key);const auto restore=qScopeGuard([&]{RuntimePaths::setUserData(key,previous.isValid()?previous:QVariantMap{});});
        QVERIFY(RuntimePaths::setUserData(key,QVariantMap{{"right",true}}));
        {FileBrowser browser;browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);QVERIFY(preview->rightDocked());preview->setRightDocked(false);}
        {FileBrowser browser;browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);QVERIFY(!preview->rightDocked());}
        QVERIFY(RuntimePaths::setUserData(key,QVariantMap{{"right",false}}));
        QWidget host;host.setProperty("independentWindowHost",QVariant::fromValue(static_cast<QObject *>(&host)));auto *layout=new QVBoxLayout(&host);auto *browser=new FileBrowser;layout->addWidget(browser);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));auto *preview=browser->window()->findChild<FileDocumentPreview *>();QVERIFY(preview);QVERIFY(preview->rightDocked());
    }
    void foldingShadowFadesWithTheExistingGeometryAnimation(){
        QTemporaryDir root;QFile file(root.filePath("note.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("preview");file.close();
        FileBrowser browser;browser.resize(900,750);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.selectIds({file.fileName()});
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);
        for(bool right:{false,true}){
            preview->setRightDocked(right);preview->setExpanded(true);QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText()=="preview");QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
            QPointer<QWidget> panel=browser.window()->findChild<QWidget *>("documentPreviewSurface");QVERIFY(panel);const int full=right?panel->width():panel->height();QCOMPARE(Surface::elevationOpacity(panel),qreal(1));
            preview->setExpanded(false);auto *motion=preview->findChild<QVariantAnimation *>();QVERIFY(motion);qreal preceding=1;
            for(int time:{0,40,80,120,159}){
                motion->setCurrentTime(time);QVERIFY(panel);const auto opacity=Surface::elevationOpacity(panel);QVERIFY(opacity<=preceding);QVERIFY(qAbs(opacity-qreal(right?panel->width():panel->height())/full)<0.000001);preceding=opacity;
            }
            motion->setCurrentTime(160);QVERIFY(!panel);QVERIFY(!previewText(browser));
        }
    }
    void textAssociationsSharePreviewContentClassification(){
        QTemporaryDir root;
        for(const auto *name:{".gitattributes",".gitignore","Makefile","custom.unknown-extension","task.sh","data.json","note.log"}){
            QFile file(root.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));file.write("name=value\n# text\n");file.close();QVERIFY2(FileTypes::textAssociation(file.fileName()),name);
            const auto result=DocumentPreview::read(file.fileName(),{});QVERIFY(result.error.isEmpty());QVERIFY(!result.text.isEmpty());
        }
        QFile binary(root.filePath("binary.unknown-extension"));QVERIFY(binary.open(QIODevice::WriteOnly));binary.write(QByteArray("header\0binary",13));binary.close();QVERIFY(!FileTypes::textAssociation(binary.fileName()));QVERIFY(!DocumentPreview::read(binary.fileName(),{}).error.isEmpty());
        QVERIFY(!FileTypes::textAssociation(root.path()));
    }
    void floatingCommandsDoNotScrollWithDocument(){
        QTemporaryDir root;QFile file(root.filePath("long.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write(QByteArray("line\n").repeated(1500));file.close();
        FileBrowser browser;browser.resize(900,750);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.selectIds({file.fileName()});
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);
        for(bool right:{false,true}){
            preview->setRightDocked(right);preview->setExpanded(true);QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().size()>7000);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
            auto *view=previewText(browser);auto *lock=browser.window()->findChild<QAbstractButton *>("documentPreviewLock");auto *close=browser.window()->findChild<QAbstractButton *>("documentPreviewClose");QVERIFY(lock&&close);
            const auto lockPosition=lock->mapTo(&browser,QPoint()),closePosition=close->mapTo(&browser,QPoint());QVERIFY(view->verticalScrollBar()->maximum()>0);
            for(int value:{view->verticalScrollBar()->maximum(),0,view->verticalScrollBar()->maximum()/2}){
                view->verticalScrollBar()->setValue(value);QCoreApplication::processEvents();QCOMPARE(lock->mapTo(&browser,QPoint()),lockPosition);QCOMPARE(close->mapTo(&browser,QPoint()),closePosition);QVERIFY(lock->isVisible());QVERIFY(!browser.grab().isNull());
            }
            QTest::mouseClick(lock,Qt::LeftButton);QVERIFY(preview->locked());QTest::mouseClick(lock,Qt::LeftButton);QVERIFY(!preview->locked());
            if(right)preview->setExpanded(false);else QTest::mouseClick(close,Qt::LeftButton);
            QTRY_VERIFY(!previewText(browser));
        }
    }
    void imageViewAnchorsZoomPansAndUsesSharedCopyMenu(){
        QImage raster(80,40,QImage::Format_ARGB32_Premultiplied);raster.fill(Qt::red);
        QTemporaryDir root;const auto path=root.filePath("picture.png");QVERIFY(raster.save(path));
        ImageView view;view.resize(400,240);view.setImage(raster,path);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));
        QImage rendered(view.size(),QImage::Format_ARGB32_Premultiplied);rendered.fill(Qt::transparent);QPainter metadataPainter(&rendered);view.render(&metadataPainter);metadataPainter.end();
        ImageView blank;blank.resize(view.size());QImage baseline(blank.size(),QImage::Format_ARGB32_Premultiplied);baseline.fill(Qt::transparent);QPainter baselinePainter(&baseline);blank.render(&baselinePainter);baselinePainter.end();
        QCOMPARE(rendered.pixel(Theme::dp(4),Theme::dp(4)),baseline.pixel(Theme::dp(4),Theme::dp(4)));
        const QPointF anchor(90,70);const auto source=view.imagePosition(anchor);const auto key=view.image().cacheKey();
        const int interfaceScale=Theme::scalePercent();QWheelEvent wheel(anchor,view.mapToGlobal(anchor.toPoint()),{},QPoint(0,120),Qt::NoButton,Qt::ControlModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(&view,&wheel);QCOMPARE(Theme::scalePercent(),interfaceScale);
        QVERIFY(QLineF(view.imagePosition(anchor),source).length()<0.000001);QCOMPARE(view.image().cacheKey(),key);
        const auto original=view.imageRect();const auto send=[&](QEvent::Type type,QPoint local,Qt::MouseButton button,Qt::MouseButtons buttons){QMouseEvent event(type,local,view.mapToGlobal(local),button,buttons,Qt::NoModifier);QApplication::sendEvent(&view,&event);};
        send(QEvent::MouseButtonPress,{100,100},Qt::LeftButton,Qt::LeftButton);send(QEvent::MouseMove,{164,132},Qt::NoButton,Qt::LeftButton);send(QEvent::MouseButtonRelease,{164,132},Qt::LeftButton,Qt::NoButton);
        QCOMPARE(view.imageRect().topLeft(),original.topLeft()+QPointF(64,32));QCOMPARE(view.image().cacheKey(),key);
        QContextMenuEvent context(QContextMenuEvent::Mouse,QPoint(20,20),view.mapToGlobal(QPoint(20,20)));QApplication::sendEvent(&view,&context);
        auto *menu=view.findChild<QMenu *>("imageViewMenu");QVERIFY(dynamic_cast<AppMenu *>(menu));QCOMPARE(menu->actions().size(),2);
        auto *copy=menu->findChild<QAction *>("imageViewCopy");auto *external=menu->findChild<QAction *>("imageViewOpenExternal");QVERIFY(copy);QVERIFY(external);QVERIFY(external->isEnabled());
        menu->close();copy->trigger();QVERIFY(QApplication::clipboard()->mimeData()->hasImage());QVERIFY(QApplication::clipboard()->mimeData()->hasUrls());QCOMPARE(QApplication::clipboard()->image(),raster);
        QVERIFY(view.findChild<QWidget *>("sharedToastSurface"));
    }
    void imageDetailDemandTracksPhysicalViewportAndPreservesFit(){
        ImageView view;view.resize(240,600);view.show();
        QVERIFY(QTest::qWaitForWindowExposed(&view));
        QList<int> requests;view.setDetailRequest([&](int side){requests.append(side);});
        QImage initial(256,256,QImage::Format_ARGB32_Premultiplied);initial.fill(Qt::green);
        view.setImage(initial,{},QSize(4096,4096));
        const int physicalSide=qCeil(240*view.devicePixelRatioF());
        if(physicalSide>256){QVERIFY(!requests.isEmpty());QVERIFY(requests.last()>=physicalSide);}
        requests.clear();view.resize(900,900);QCoreApplication::processEvents();
        QVERIFY(!requests.isEmpty());QVERIFY(requests.last()>=qCeil(900*view.devicePixelRatioF()));
        const auto fitted=view.imageRect();
        QImage detail(2048,2048,QImage::Format_ARGB32_Premultiplied);detail.fill(Qt::green);
        view.setImage(detail,{},QSize(4096,4096),0,true);
        QCOMPARE(view.imageRect(),fitted);
        view.resize(320,640);QCoreApplication::processEvents();
        QCOMPARE(view.imageRect().size(),QSizeF(320,320));
        const auto point=view.rect().center();QWheelEvent wheel(point,view.mapToGlobal(point),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(&view,&wheel);const auto zoomed=view.imageRect();
        view.setImage(detail,{},QSize(4096,4096),0,true);QCOMPARE(view.imageRect(),zoomed);
    }
    void nativeHdrPreviewUsesTheSharedWorkerDemandAndRetiresRequests(){
        QTemporaryDir root;const auto path=root.filePath("demand.hdr");
        QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("#?RADIANCE\nFORMAT=32-bit_rle_rgbe\n\n-Y 512 +X 1024\n");
        const QByteArray row=QByteArray::fromHex("20408080").repeated(1024);
        for(int y=0;y<512;++y)QCOMPARE(file.write(row),qint64(row.size()));file.close();
        QObject consumer;DocumentPreview::Result result;bool received=false;
        DocumentPreview::request(&consumer,path,[&](DocumentPreview::Result value){result=std::move(value);received=true;},1024,768);
        QTRY_VERIFY_WITH_TIMEOUT(received,10000);QVERIFY2(result.error.isEmpty(),qPrintable(result.error));
        QCOMPARE(result.sourceSize,QSize(1024,512));QCOMPARE(result.image.size(),QSize(768,384));
        QCOMPARE(result.image.pixelColor(400,200).alpha(),255);
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
        result={};DocumentPreview::cancel(&consumer);
    }
    void squareImagePreviewInitialPixelsFollowViewportDemand(){
        QTemporaryDir root;QImage source(1254,1254,QImage::Format_ARGB32_Premultiplied);source.fill(QColor(30,150,230,127));
        const auto path=root.filePath("square.png");QVERIFY(source.save(path));
        QWidget constructionHost;Surface hostCard(Surface::Kind::Settings);hostCard.resize(900,750);
        FileBrowser browser(nullptr,&constructionHost);browser.setParent(&hostCard);browser.setGeometry(hostCard.rect());hostCard.show();
        QVERIFY(QTest::qWaitForWindowExposed(&hostCard));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.selectIds({path});
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setExpanded(true);
        const auto image=[&]{return dynamic_cast<ImageView *>(browser.window()->findChild<QWidget *>("documentPreviewImage"));};
        QTRY_VERIFY(image()&&!image()->image().isNull());QTRY_COMPARE(DocumentPreview::activeRequests(),0);
        const int desired=qCeil(qMax(image()->imageRect().width(),image()->imageRect().height())*image()->devicePixelRatioF());
        QCOMPARE(image()->sourceSize(),source.size());
        QVERIFY(image()->image().width()>=qMin(desired,source.width()));
        QVERIFY(image()->image().width()<=qMax(256,desired*2));
        if(desired<512)QVERIFY(image()->image().sizeInBytes()<2*1024*1024);
        QPointer<ImageView> retired=image();preview->setExpanded(false);QTRY_VERIFY(!retired);
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
    }
    void imagePreviewUsesBoundedWorkerAndSiblingSelection(){
        QTemporaryDir root;QImage first(1800,900,QImage::Format_RGB32);first.fill(Qt::green);QImage second(80,40,QImage::Format_RGB32);second.fill(Qt::blue);
        const auto a=root.filePath("a.png"),b=root.filePath("b.png");QVERIFY(first.save(a));QVERIFY(second.save(b));
        QFile textFile(root.filePath("note.txt"));QVERIFY(textFile.open(QIODevice::WriteOnly));textFile.write("document");textFile.close();
        QWidget constructionHost;Surface hostCard(Surface::Kind::Settings);hostCard.resize(900,750);FileBrowser browser(nullptr,&constructionHost);browser.setParent(&hostCard);browser.setGeometry(hostCard.rect());hostCard.show();QVERIFY(QTest::qWaitForWindowExposed(&hostCard));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.sort(0,Qt::AscendingOrder);browser.selectIds({a});
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);QCOMPARE(DocumentPreview::activeRequests(),0);preview->setExpanded(true);
        const auto image=[&]{return dynamic_cast<ImageView *>(browser.window()->findChild<QWidget *>("documentPreviewImage"));};
        QTRY_VERIFY(image()&&!image()->image().isNull());QVERIFY(!previewText(browser));QVERIFY(image()->image().size().width()<=1024);QVERIFY(image()->image().sizeInBytes()<=4*1024*1024);
        // Floating commands survive content replacement together with their
        // actions. Force the real paint path, which dereferences the action.
        for(const auto *name:{"documentPreviewLock","documentPreviewClose"}){
            auto *button=browser.window()->findChild<QAbstractButton *>(name);QVERIFY(button);
            QCOMPARE(button->findChildren<QAction *>(QString(),Qt::FindDirectChildrenOnly).size(),1);
            QVERIFY(!button->grab().isNull());
        }
        auto *next=browser.window()->findChild<QAbstractButton *>("documentPreviewNext");auto *previous=browser.window()->findChild<QAbstractButton *>("documentPreviewPrevious");QVERIFY(next&&next->isVisible());QVERIFY(previous&&previous->isVisible());
        QCOMPARE(image()->sourceSize(),first.size());QCOMPARE(image()->sourceBytes(),quint64(QFileInfo(a).size()));
        preview->setRightDocked(false);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());auto *surface=browser.window()->findChild<QWidget *>("documentPreviewSurface");QVERIFY(surface);auto *card=surface->parentWidget();QVERIFY(card&&card!=&browser);QCOMPARE(surface->x(),0);QCOMPARE(surface->width(),card->width());
        preview->setRightDocked(true);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());auto *toggle=browser.window()->findChild<QWidget *>("documentPreviewToggle");auto *placement=browser.window()->findChild<QWidget *>("documentPreviewPlacement");QVERIFY(toggle&&placement);QCOMPARE(toggle->parentWidget(),card);QVERIFY(toggle->y()>=next->mapTo(card,QPoint(0,next->height())).y()+Theme::dp(8));QVERIFY(placement->y()>toggle->geometry().bottom());QVERIFY(toggle->isVisible());
        auto *active=browser.activeView();QVERIFY(active);QCOMPARE(surface->geometry().top(),active->mapTo(card,QPoint()).y());QCOMPARE(surface->geometry().bottom(),browser.window()->findChild<QWidget *>("browserFooter")->mapTo(card,QPoint()).y()-1);QCOMPARE(surface->geometry().right(),card->width()-1);
        QElapsedTimer input;input.start();for(int i=0;i<10;++i){const auto point=image()->rect().center();QWheelEvent wheel(point,image()->mapToGlobal(point),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(image(),&wheel);}QVERIFY(input.elapsed()<50);
        QTRY_VERIFY_WITH_TIMEOUT(!image()->regionImage().isNull(),5000);
        QVERIFY(QRect(QPoint(),first.size()).contains(image()->regionSource()));
        QVERIFY(image()->regionImage().sizeInBytes()<first.sizeInBytes());
        QVERIFY(image()->regionImage().pixelColor(image()->regionImage().rect().center())==QColor(Qt::green));
        QCOMPARE(browser.adjacentImage(a,1),b);QTest::mouseClick(next,Qt::LeftButton);QTRY_COMPARE(preview->displayedPath(),b);QTRY_VERIFY(image()&&image()->image().size()==second.size());QCOMPARE(browser.selectedIds(),QStringList{b});
        preview->setLocked(true);QTest::mouseClick(previous,Qt::LeftButton);QTRY_COMPARE(preview->displayedPath(),a);QTRY_VERIFY(image()&&image()->image().width()>=256);preview->setLocked(false);
        image()->setFocus();QTRY_VERIFY(image()->hasFocus());QTest::keyClick(image(),Qt::Key_Right);
        QTRY_COMPARE(preview->displayedPath(),b);QTRY_VERIFY(image()&&image()->image().size()==second.size());QCOMPARE(browser.selectedIds(),QStringList{b});
        preview->setLocked(true);image()->setFocus();QTest::keyClick(image(),Qt::Key_Left);
        QTRY_COMPARE(preview->displayedPath(),a);QTRY_VERIFY(image()&&image()->image().width()>=256);preview->setLocked(false);
        for(int cycle=0;cycle<16;++cycle){
            preview->setRightDocked(cycle%2);browser.selectIds({textFile.fileName()});QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText()=="document");QVERIFY(!image());
            browser.selectIds({b});QTRY_VERIFY(image()&&image()->image().size()==second.size());QVERIFY(!previewText(browser));
            auto *lock=browser.window()->findChild<QAbstractButton *>("documentPreviewLock");QVERIFY(lock&&lock->isVisible());QCOMPARE(lock->parentWidget(),browser.window()->findChild<QWidget *>("documentPreviewSurface"));
            QCOMPARE(lock->findChildren<QAction *>(QString(),Qt::FindDirectChildrenOnly).size(),1);QVERIFY(!lock->grab().isNull());
            QTest::mouseClick(lock,Qt::LeftButton);QVERIFY(preview->locked());browser.selectIds({textFile.fileName()});QCOMPARE(preview->displayedPath(),b);QVERIFY(image());
            QTest::mouseClick(lock,Qt::LeftButton);QVERIFY(!preview->locked());QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText()=="document");
            browser.selectIds({b});QTRY_VERIFY(image()&&image()->image().size()==second.size());QVERIFY(!browser.grab().isNull());
        }
        preview->setRightDocked(false);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        auto *close=browser.window()->findChild<QAbstractButton *>("documentPreviewClose");QVERIFY(close&&close->isVisible());QCOMPARE(close->parentWidget(),browser.window()->findChild<QWidget *>("documentPreviewSurface"));
        QPointer<QWidget> retired=image();QTest::mouseClick(close,Qt::LeftButton);QVERIFY(!preview->expanded());QTRY_VERIFY(!retired);QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
    }
    void multiGigabyteEncodedImageDoesNotBlockOrFailAdmission(){
        QTemporaryDir root;const auto path=root.filePath("large-container.png");
        QImage source(320,180,QImage::Format_RGB32);source.fill(Qt::magenta);QVERIFY(source.save(path));
#ifdef Q_OS_WIN
        const auto native=QDir::toNativeSeparators(path);
        const auto handle=CreateFileW(reinterpret_cast<LPCWSTR>(native.utf16()),FILE_WRITE_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        QVERIFY(handle!=INVALID_HANDLE_VALUE);DWORD bytes=0;
        const bool sparse=DeviceIoControl(handle,FSCTL_SET_SPARSE,nullptr,0,nullptr,0,&bytes,nullptr)!=FALSE;
        CloseHandle(handle);QVERIFY(sparse);
#endif
        QFile encoded(path);QVERIFY(encoded.open(QIODevice::ReadWrite));QVERIFY(encoded.resize(qint64(2)*1024*1024*1024));encoded.close();
        QCOMPARE(QFileInfo(path).size(),qint64(2)*1024*1024*1024);
        FileBrowser browser;browser.resize(760,560);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.selectIds({path});
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);QElapsedTimer input;input.start();preview->setExpanded(true);QVERIFY(input.elapsed()<50);
        const auto image=[&]{return dynamic_cast<ImageView *>(browser.window()->findChild<QWidget *>("documentPreviewImage"));};
        QTRY_VERIFY_WITH_TIMEOUT(image()&&!image()->image().isNull(),30000);QCOMPARE(image()->sourceSize(),source.size());
        QCOMPARE(image()->sourceBytes(),quint64(QFileInfo(path).size()));
        QVERIFY(image()->image().width()<=source.width());QVERIFY(image()->image().height()<=source.height());
        QCOMPARE(image()->image().pixelColor(0,0),QColor(Qt::magenta));
        const auto point=image()->rect().center();
        for(int i=0;i<4;++i){QWheelEvent wheel(point,image()->mapToGlobal(point),{},QPoint(0,120),Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(image(),&wheel);}
        QTRY_VERIFY_WITH_TIMEOUT(image()->image().size()==source.size()||!image()->regionImage().isNull(),30000);
        if(!image()->regionImage().isNull()){
            QVERIFY(!image()->regionSource().isEmpty());
            QCOMPARE(image()->regionImage().pixelColor(image()->regionImage().rect().center()),QColor(Qt::magenta));
        }
        preview->setExpanded(false);QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
    }
    void directorySelectionFollowsLockAndRetiresOnFold(){
        QTemporaryDir root;QVERIFY(QDir(root.path()).mkpath("Folder/Sub"));QFile nested(root.filePath("Folder/Sub/note.txt"));QVERIFY(nested.open(QIODevice::WriteOnly));nested.close();QFile file(root.filePath("note.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("document body");file.close();
        FileBrowser browser;browser.resize(900,750);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);
        for(int cycle=0;cycle<12;++cycle){
            preview->setRightDocked(cycle%2);browser.selectIds({root.filePath("Folder")});preview->setExpanded(true);
            QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().contains("|-- Sub/"));QVERIFY(previewText(browser)->toPlainText().contains("note.txt"));
            preview->setLocked(true);browser.selectIds({file.fileName()});QVERIFY(previewText(browser)->toPlainText().contains("|-- Sub/"));
            preview->setLocked(false);QTRY_COMPARE(previewText(browser)->toPlainText(),QString("document body"));
            preview->setExpanded(false);QTRY_VERIFY(!previewText(browser));QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
        }
    }
    void directoryPreviewStreamsBoundedHierarchyAndCancels(){
        QTemporaryDir root;QDir dir(root.path());QVERIFY(dir.mkpath("Upper/Sub"));QVERIFY(dir.mkpath("Empty"));
        const auto leaf=QString::fromUtf16(u"Upper/Sub/\u6587\u6863.txt");
        for(const auto &name:{leaf,QString(".hidden"),QString("Top.txt")}){QFile file(dir.filePath(name));QVERIFY(file.open(QIODevice::WriteOnly));file.write("body must not be read");}
        auto result=DocumentPreview::read(root.path(),{});QVERIFY2(result.error.isEmpty(),qPrintable(result.error));
        QVERIFY(result.text.contains("|-- Upper/\n"));QVERIFY(result.text.contains("    |-- Sub/\n"));QVERIFY(result.text.contains(QString::fromUtf16(u"        |-- \u6587\u6863.txt\n")));
        QVERIFY(result.text.contains("|-- Empty/\n"));QVERIFY(result.text.contains(".hidden"));QVERIFY(!result.text.contains("body must not be read"));QCOMPARE(result.bytesRead,quint64(0));QVERIFY(!result.truncated);
        for(int i=0;i<900;++i){QFile file(dir.filePath(QString("wide-%1.txt").arg(i)));QVERIFY(file.open(QIODevice::WriteOnly));}
        int prefixes=0;result=DocumentPreview::read(root.path(),{},[&](DocumentPreview::Result prefix){++prefixes;QVERIFY(!prefix.complete);QVERIFY(prefix.text.size()<DocumentPreview::CharacterLimit);},256);
        QCOMPARE(prefixes,1);QVERIFY(result.truncated);QCOMPARE(result.text.size(),DocumentPreview::CharacterLimit);QCOMPARE(result.bytesRead,quint64(0));
        auto cancel=std::make_shared<std::atomic_bool>(false);result=DocumentPreview::read(root.path(),cancel,[&](DocumentPreview::Result){cancel->store(true);},256);QVERIFY(cancel->load());QVERIFY(result.text.isEmpty());
        QTemporaryDir deep;QString directory=deep.path();for(int i=0;i<80;++i){directory+="/d";QVERIFY(QDir().mkpath(directory));}
        result=DocumentPreview::read(deep.path(),{});QVERIFY(result.truncated);QCOMPARE(result.text.size(),DocumentPreview::CharacterLimit);
#ifndef Q_OS_WIN
        QTemporaryDir linked;QVERIFY(QFile::link(root.path(),linked.filePath("back")));
        result=DocumentPreview::read(linked.path(),{});QVERIFY(result.text.contains("back/"));QVERIFY(!result.text.contains("Upper"));QVERIFY(!result.truncated);
#endif
    }
    void previewOccludesRowHoverInEveryMode_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void previewOccludesRowHoverInEveryMode(){
        QFETCH(int,mode);QTemporaryDir root;
        for(int i=0;i<200;++i){QFile file(root.filePath(QString("item%1.txt").arg(i)));QVERIFY(file.open(QIODevice::WriteOnly));file.write("preview");}
        FileBrowser browser;browser.resize(900,750);browser.setMode(static_cast<FileBrowser::Mode>(mode));browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setExpanded(true);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        for(bool right:{false,true}){
            preview->setRightDocked(right);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
            auto *view=browser.activeView();auto *surface=browser.window()->findChild<QWidget *>("documentPreviewSurface");QVERIFY(surface);
            QPoint global;bool found=false;
            for(int y=20;y<surface->height()-20&&!found;y+=8)for(int x=20;x<surface->width()-20&&!found;x+=8){
                const auto candidate=surface->mapToGlobal(QPoint(x,y));
                const auto local=view->viewport()->mapFromGlobal(candidate);
                if(view->viewport()->rect().contains(local)&&view->indexAt(local).isValid()){global=candidate;found=true;}
            }
            QVERIFY(found);const auto local=view->viewport()->mapFromGlobal(global);
            QVERIFY(!PopupSurface::acceptsPointer(view->viewport(),global));
            SelectionBand::trackPointer(view,local);QVERIFY(!view->property("filePointerIndex").value<QPersistentModelIndex>().isValid());
            QVERIFY(PopupSurface::acceptsPointer(previewText(browser)->viewport(),global));
        }
        preview->setExpanded(false);QTRY_VERIFY(!previewText(browser));
    }
    void edgeResizeUsesSharedCollapseAndRecoversAfterCancel_data(){
        QTest::addColumn<bool>("right");QTest::newRow("bottom")<<false;QTest::newRow("right")<<true;
    }
    void edgeResizeUsesSharedCollapseAndRecoversAfterCancel(){
        QFETCH(bool,right);QTemporaryDir root;const auto path=root.filePath("dense.docx");QVERIFY(denseOffice(path));
        FileBrowser browser;browser.resize(900,750);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.selectIds({path});
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setRightDocked(right);preview->setExpanded(true);
        QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().size()==10000);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        auto *surface=browser.window()->findChild<QWidget *>("documentPreviewSurface");auto *boundary=browser.window()->findChild<QWidget *>("documentPreviewResizeBoundary");QVERIFY(surface);QVERIFY(boundary);
        const int original=right?surface->width():surface->height();const auto offset=[&](int pixels){return right?QPoint(pixels,0):QPoint(0,pixels);};
        const auto send=[&](QEvent::Type type,QPoint global,Qt::MouseButton button,Qt::MouseButtons buttons){QMouseEvent event(type,boundary->mapFromGlobal(global),global,button,buttons,Qt::NoModifier);QApplication::sendEvent(boundary,&event);};
        auto origin=boundary->mapToGlobal(boundary->rect().center());send(QEvent::MouseButtonPress,origin,Qt::LeftButton,Qt::LeftButton);
        QElapsedTimer clock;clock.start();send(QEvent::MouseMove,origin+offset(original+30),Qt::NoButton,Qt::LeftButton);
        QCOMPARE(right?surface->width():surface->height(),0);QVERIFY(clock.elapsed()<500);QVERIFY(preview->expanded());
        send(QEvent::MouseButtonRelease,origin+offset(original+30),Qt::LeftButton,Qt::NoButton);QVERIFY(!preview->expanded());QTRY_VERIFY(!previewText(browser));
        preview->setExpanded(true);QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().size()==10000);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        surface=browser.window()->findChild<QWidget *>("documentPreviewSurface");boundary=browser.window()->findChild<QWidget *>("documentPreviewResizeBoundary");QVERIFY(surface);QVERIFY(boundary);QCOMPARE(right?surface->width():surface->height(),original);
        origin=boundary->mapToGlobal(boundary->rect().center());send(QEvent::MouseButtonPress,origin,Qt::LeftButton,Qt::LeftButton);send(QEvent::MouseMove,origin+offset(original+30),Qt::NoButton,Qt::LeftButton);
        QEvent cancel(QEvent::UngrabMouse);QApplication::sendEvent(boundary,&cancel);QVERIFY(preview->expanded());QCOMPARE(right?surface->width():surface->height(),original);
        origin=boundary->mapToGlobal(boundary->rect().center());send(QEvent::MouseButtonPress,origin,Qt::LeftButton,Qt::LeftButton);send(QEvent::MouseMove,origin+offset(original+30),Qt::NoButton,Qt::LeftButton);
        send(QEvent::MouseMove,origin+offset(20),Qt::NoButton,Qt::LeftButton);send(QEvent::MouseButtonRelease,origin+offset(20),Qt::LeftButton,Qt::NoButton);QVERIFY(preview->expanded());QCOMPARE(right?surface->width():surface->height(),original-20);
        origin=boundary->mapToGlobal(boundary->rect().center());send(QEvent::MouseButtonPress,origin,Qt::LeftButton,Qt::LeftButton);send(QEvent::MouseMove,origin+offset(original+30),Qt::NoButton,Qt::LeftButton);
        browser.hide();QVERIFY(!previewText(browser));browser.show();QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().size()==10000);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        surface=browser.window()->findChild<QWidget *>("documentPreviewSurface");boundary=browser.window()->findChild<QWidget *>("documentPreviewResizeBoundary");QCOMPARE(right?surface->width():surface->height(),original-20);
        origin=boundary->mapToGlobal(boundary->rect().center());send(QEvent::MouseButtonPress,origin,Qt::LeftButton,Qt::LeftButton);send(QEvent::MouseMove,origin+offset(original-25),Qt::NoButton,Qt::LeftButton);send(QEvent::MouseButtonRelease,origin+offset(original-25),Qt::LeftButton,Qt::NoButton);
        QVERIFY(preview->expanded());QCOMPARE(right?surface->width():surface->height(),5);preview->setExpanded(false);QTRY_VERIFY(!previewText(browser));QTRY_COMPARE(DocumentPreview::activeRequests(),0);
    }
    void tabViewReplacementKeepsExpandedPreviewAboveEveryMode_data(){
        QTest::addColumn<int>("mode");for(int mode=0;mode<3;++mode)QTest::newRow(qPrintable(QString::number(mode)))<<mode;
    }
    void tabViewReplacementKeepsExpandedPreviewAboveEveryMode(){
        QFETCH(int,mode);QTemporaryDir root;QDir directory(root.path());QVERIFY(directory.mkdir("One"));QVERIFY(directory.mkdir("Two"));
        const auto one=root.filePath("One"),two=root.filePath("Two");
        for(const auto &path:{one,two}){QFile file(path+"/note.txt");QVERIFY(file.open(QIODevice::WriteOnly));file.write(path==one?"first":"second");}
        TemplateWindow host;host.resize(1000,740);host.restoreNavigation();host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *browser=host.findChild<FileBrowser *>();QVERIFY(browser);QVERIFY(browser->navigate(one));QTRY_VERIFY(browser->settleRestoration());browser->setMode(static_cast<FileBrowser::Mode>(mode));
        browser->selectIds({one+"/note.txt"});auto *preview=browser->window()->findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setExpanded(true);
        QTRY_VERIFY(previewText(*browser)&&previewText(*browser)->toPlainText()=="first");QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        auto *tabs=WindowFolderTabs::forBrowser(browser);QVERIFY(tabs);QVERIFY(tabs->open(two));QTRY_COMPARE(browser->directory(),two);QTRY_VERIFY(browser->settleRestoration());browser->selectIds({two+"/note.txt"});
        QTRY_COMPARE(previewText(*browser)->toPlainText(),QString("second"));
        auto *surface=browser->window()->findChild<QWidget *>("documentPreviewSurface");QVERIFY(surface);
        auto *card=surface->parentWidget();QVERIFY(card);const auto point=surface->mapTo(card,surface->rect().center());auto *hit=card->childAt(point);QVERIFY(hit);
        QVERIFY2(hit==surface||surface->isAncestorOf(hit),qPrintable(QString("Preview occluded by %1").arg(hit->metaObject()->className())));
        const int spread=Theme::surfaceShadowInset();const auto shadowRect=surface->geometry().adjusted(-spread,-spread,spread,spread).translated(0,Theme::dp(2));QWidget *panelShadow=nullptr;
        for(auto *shadow:card->findChildren<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly))if(shadow->geometry()==shadowRect)panelShadow=shadow;
        QVERIFY(panelShadow);const auto stack=card->children();QVERIFY(stack.indexOf(panelShadow)<stack.indexOf(surface));
        tabs->activate(0);QTRY_COMPARE(browser->directory(),one);QTRY_VERIFY(browser->settleRestoration());browser->selectIds({one+"/note.txt"});QTRY_COMPARE(previewText(*browser)->toPlainText(),QString("first"));
        hit=card->childAt(surface->mapTo(card,surface->rect().center()));QVERIFY(hit);QVERIFY(hit==surface||surface->isAncestorOf(hit));
        browser->setMode(static_cast<FileBrowser::Mode>((mode+1)%3));QTRY_VERIFY(browser->settleRestoration());
        hit=card->childAt(surface->mapTo(card,surface->rect().center()));QVERIFY(hit);QVERIFY(hit==surface||surface->isAncestorOf(hit));
    }
    void oneSurfaceKeepsSharedShadowFloatingLockAndRightEdgeCommands(){
        const bool dark=Theme::dark;const int scale=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setDark(dark);Theme::setScalePercent(scale);});
        QTemporaryDir root;QFile file(root.filePath("note.md"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("# Preview\n\nSingle surface content.");file.close();
        MarkdownView standalone;QVERIFY(standalone.findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly));
        for(bool night:{false,true}){
            Theme::setDark(night);FileBrowser browser;browser.resize(900,800);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.selectIds({file.fileName()});
            auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);
            for(int percent:{85,100,105,107,125,150,200})for(bool right:{false,true}){
                Theme::setScalePercent(percent);preview->setRightDocked(right);preview->setExpanded(true);
                QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().contains("Single surface"));QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
                auto *view=previewText(browser);auto *surface=browser.window()->findChild<QWidget *>("documentPreviewSurface");QVERIFY(surface);QCOMPARE(view->geometry(),surface->rect());QCOMPARE(surface->layout()->count(),1);
                QCOMPARE(view->font(),view->document()->defaultFont());QCOMPARE(QFontMetrics(view->font()).height(),QFontMetrics(view->document()->defaultFont()).height());
                QVERIFY(!view->findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly));QVERIFY(surface->findChild<QObject *>("sharedSurfaceElevation",Qt::FindDirectChildrenOnly));
                const QRect viewport(view->viewport()->mapTo(surface,QPoint()),view->viewport()->size());
                auto *lock=browser.window()->findChild<QWidget *>("documentPreviewLock");QVERIFY(lock);QCOMPARE(lock->parentWidget(),surface);QVERIFY(viewport.contains(lock->geometry()));
                QCOMPARE(viewport.right()-lock->geometry().right(),Theme::dp(8));
                auto *close=browser.window()->findChild<QWidget *>("documentPreviewClose");QVERIFY(close);QCOMPARE(close->parentWidget(),surface);QVERIFY(close->isVisible());
                QVERIFY(viewport.contains(close->geometry()));QCOMPARE(lock->x()-close->geometry().right()-1,Theme::dp(4));
                const auto actual=close->grab().toImage();auto *button=dynamic_cast<ActionButton *>(close);QVERIFY(button);button->setGlyph("close-action");button->setGlyphScale(75);QCOMPARE(close->grab().toImage(),actual);
                QCOMPARE(Surface::elevationStrength(surface),night?2.2:1.);
                const int spread=Theme::surfaceShadowInset();const auto shadowRect=surface->geometry().adjusted(-spread,-spread,spread,spread).translated(0,Theme::dp(2));QWidget *sharedShadow=nullptr;
                for(auto *shadow:browser.findChildren<QWidget *>("sharedSurfaceShadow",Qt::FindDirectChildrenOnly))if(shadow->isVisible()&&shadow->geometry()==shadowRect)sharedShadow=shadow;
                QVERIFY(sharedShadow);
                if(percent==100){
                    const auto with=browser.grab().toImage();sharedShadow->hide();const auto without=browser.grab().toImage();sharedShadow->show();sharedShadow->stackUnder(surface);
                    const auto region=QRegion(shadowRect.intersected(browser.rect())).subtracted(QRegion(surface->geometry()));bool painted=false;
                    const qreal ratio=with.devicePixelRatio();
                    for(const auto &rect:region)for(int y=rect.top();y<=rect.bottom()&&!painted;++y)for(int x=rect.left();x<=rect.right()&&!painted;++x)
                        painted=with.pixel(qMin(with.width()-1,qRound(x*ratio)),qMin(with.height()-1,qRound(y*ratio)))!=without.pixel(qMin(without.width()-1,qRound(x*ratio)),qMin(without.height()-1,qRound(y*ratio)));
                    QVERIFY2(painted,qPrintable(QString("Shadow has no visible pixels: night=%1 right=%2").arg(night).arg(right)));
                }
                QTest::mouseClick(lock,Qt::LeftButton);QVERIFY(preview->locked());QTest::mouseClick(lock,Qt::LeftButton);QVERIFY(!preview->locked());
                auto *toggle=browser.window()->findChild<QWidget *>("documentPreviewToggle");auto *relocate=browser.window()->findChild<QWidget *>("documentPreviewPlacement");QVERIFY(toggle);QVERIFY(relocate);const auto expandedCommand=toggle->geometry();
                if(right){QCOMPARE(toggle->geometry().right(),toggle->parentWidget()->width()-1);QCOMPARE(relocate->x(),toggle->x());QVERIFY(toggle->isVisible());QVERIFY(toggle->parentWidget()->childAt(toggle->geometry().center())==toggle);}
                if(right&&percent==100)QVERIFY(browser.grab().save(QCoreApplication::applicationDirPath()+(night?"/document-preview-single-surface-night.png":"/document-preview-single-surface-day.png")));
                if(!right&&percent==100)QVERIFY(browser.grab().save(QCoreApplication::applicationDirPath()+(night?"/document-preview-single-surface-bottom-night.png":"/document-preview-single-surface-bottom-day.png")));
                QTest::mouseClick(right?toggle:close,Qt::LeftButton);QVERIFY(!preview->expanded());QTRY_VERIFY(!previewText(browser));if(right)QCOMPARE(toggle->geometry(),expandedCommand);QVERIFY(!relocate->isVisible());QVERIFY(!browser.window()->findChild<QWidget *>("documentPreviewClose"));
            }
        }
    }
    void revealKeepsViewportStableAndInterruptedCollapseRetires_data(){
        QTest::addColumn<bool>("right");QTest::newRow("bottom")<<false;QTest::newRow("right")<<true;
    }
    void revealKeepsViewportStableAndInterruptedCollapseRetires(){
        QFETCH(bool,right);QTemporaryDir root;const auto path=root.filePath("dense.docx");QVERIFY(denseOffice(path));
        const int savedScale=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(savedScale);});
        Theme::setScalePercent(107);FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());browser.selectIds({path});
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);preview->setRightDocked(right);preview->setExpanded(true);
        QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().size()==10000);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        auto *view=previewText(browser);const auto geometry=view->geometry();const auto pixels=view->grab().toImage();
        QElapsedTimer clock;clock.start();preview->setExpanded(false);auto *motion=preview->findChild<QVariantAnimation *>();QVERIFY(motion);
        motion->setCurrentTime(120);QVERIFY2(clock.elapsed()<500,"Collapse must not reflow dense text at narrow widths");QCOMPARE(view->geometry(),geometry);
        auto *surface=browser.window()->findChild<QWidget *>("documentPreviewSurface");QVERIFY(surface);QVERIFY(right?surface->width()<geometry.width():surface->height()<geometry.height());
        preview->setExpanded(true);QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().size()==10000);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        QCOMPARE(previewText(browser)->geometry(),geometry);QCOMPARE(previewText(browser)->grab().toImage(),pixels);
        QVERIFY(surface->layout()->isEnabled());
        preview->setExpanded(false);QVERIFY(preview->findChild<QVariantAnimation *>());browser.resize(901,651);
        QTRY_VERIFY(!previewText(browser));QVERIFY(!preview->findChild<QVariantAnimation *>());QTRY_COMPARE(DocumentPreview::activeRequests(),0);
        preview->setExpanded(true);browser.hide();QVERIFY(!previewText(browser));QVERIFY(preview->expanded());
        browser.show();QTRY_VERIFY(previewText(browser)&&previewText(browser)->toPlainText().size()==10000);
        for(int i=0;i<6;++i)preview->setExpanded(i%2==0);
        browser.resize(902,652);QTRY_VERIFY(!previewText(browser));QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
    }
    void narrowViewportCollapseMeasuresLayoutSeparately(){
        QString html="<p style=\"font-family:Calibri;font-size:11pt\">";
        for(int i=0;i<10000;++i)html+="<font color="+QString(i%2?"#2266cc":"#cf321a")+">x</font>";
        html+="</p>";QJsonArray samples;QImage reference;
        for(bool stable:{false,true}){
            QWidget host;host.resize(500,500);QWidget clip(&host);clip.setGeometry(0,0,320,400);MarkdownView view(&clip);view.setGeometry(0,0,320,400);
            host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));view.setHtml(html);QCoreApplication::processEvents();
            const auto pixels=view.grab().toImage();if(reference.isNull())reference=pixels;else QCOMPARE(pixels,reference);QElapsedTimer clock;clock.start();
            for(int width:{280,220,160,100,60,30,15,0}){
                clip.resize(width,400);if(!stable)view.resize(width,400);QCoreApplication::processEvents();
            }
            const auto collapseUs=clock.nsecsElapsed()/1000;clip.resize(320,400);view.resize(320,400);QCoreApplication::processEvents();
            QCOMPARE(view.grab().toImage(),pixels);
            samples.append(QJsonObject{{"stableViewport",stable},{"collapseUs",collapseUs}});
        }
        QFile evidence(QCoreApplication::applicationDirPath()+"/document-preview-collapse-layout.json");QVERIFY(evidence.open(QIODevice::WriteOnly));evidence.write(QJsonDocument(samples).toJson());
    }
    void transparentOfficeBackgroundDoesNotBecomeBlack_data(){
        QTest::addColumn<QString>("suffix");QTest::newRow("odt")<<QString("odt");QTest::newRow("docx")<<QString("docx");
    }
    void transparentOfficeBackgroundDoesNotBecomeBlack(){
        QFETCH(QString,suffix);QTemporaryDir root;const auto path=root.filePath("background."+suffix);Members members;
        if(suffix=="odt")members.insert("content.xml","<office:document-content xmlns:office=\"urn:office\" xmlns:style=\"urn:style\" xmlns:text=\"urn:text\" xmlns:fo=\"urn:fo\"><office:automatic-styles><style:style style:name=\"Clear\"><style:text-properties fo:background-color=\"transparent\"/></style:style><style:style style:name=\"Black\"><style:text-properties fo:background-color=\"#000000\"/></style:style></office:automatic-styles><office:body><office:text><text:p><text:span text:style-name=\"Clear\">clear</text:span><text:span text:style-name=\"Black\">black</text:span></text:p></office:text></office:body></office:document-content>");
        else members.insert("word/document.xml","<w:document xmlns:w=\"urn:w\"><w:body><w:p><w:r><w:rPr><w:highlight w:val=\"transparent\"/></w:rPr><w:t>clear</w:t></w:r><w:r><w:rPr><w:highlight w:val=\"black\"/></w:rPr><w:t>black</w:t></w:r></w:p></w:body></w:document>");
        QVERIFY(zipFile(path,members));const auto result=DocumentPreview::read(path,{});QVERIFY(result.error.isEmpty());
        QTextDocument document;document.setHtml(result.text);QCOMPARE(document.toPlainText(),QString("clearblack"));
        QTextCursor clear(&document);clear.setPosition(1);QCOMPARE(clear.charFormat().background().color().alpha(),0);
        QTextCursor black(&document);black.setPosition(6);QCOMPARE(black.charFormat().background().color(),QColor(Qt::black));
    }
    void paragraphInheritancePreservesBackgroundAndOverrides_data(){
        QTest::addColumn<QString>("suffix");QTest::newRow("docx")<<QString("docx");QTest::newRow("odt")<<QString("odt");
    }
    void paragraphInheritancePreservesBackgroundAndOverrides(){
        QFETCH(QString,suffix);QTemporaryDir root;const auto path=root.filePath("paragraphs."+suffix);Members members;
        if(suffix=="docx"){
            members.insert("word/styles.xml","<w:styles xmlns:w=\"urn:w\"><w:style w:styleId=\"A\"><w:rPr><w:rFonts w:ascii=\"Calibri\"/><w:sz w:val=\"22\"/><w:color w:val=\"cf321a\"/><w:b/><w:u w:val=\"single\"/><w:highlight w:val=\"yellow\"/></w:rPr></w:style>"
                "<w:style w:styleId=\"B\"><w:rPr><w:rFonts w:ascii=\"Arial\"/><w:sz w:val=\"32\"/><w:color w:val=\"2266cc\"/><w:i/></w:rPr></w:style></w:styles>");
            members.insert("word/document.xml","<w:document xmlns:w=\"urn:w\"><w:body><w:p><w:pPr><w:pStyle w:val=\"A\"/></w:pPr><w:r><w:t>a</w:t></w:r><w:r><w:rPr><w:color w:val=\"2266cc\"/><w:i/></w:rPr><w:t>b</w:t></w:r><w:r><w:t>c</w:t></w:r></w:p>"
                "<w:p><w:pPr><w:pStyle w:val=\"B\"/></w:pPr><w:r><w:t>d</w:t></w:r><w:r><w:rPr><w:color w:val=\"00aa00\"/><w:b/></w:rPr><w:t>e</w:t></w:r><w:r><w:t>f</w:t></w:r></w:p></w:body></w:document>");
        }else{
            members.insert("content.xml","<office:document-content xmlns:office=\"urn:office\" xmlns:style=\"urn:style\" xmlns:text=\"urn:text\" xmlns:fo=\"urn:fo\"><office:automatic-styles>"
                "<style:style style:name=\"A\"><style:text-properties fo:font-family=\"Calibri\" fo:font-size=\"11pt\" fo:color=\"#cf321a\" fo:font-weight=\"bold\" fo:background-color=\"#ffff00\" style:text-underline-style=\"solid\"/></style:style>"
                "<style:style style:name=\"B\"><style:text-properties fo:font-family=\"Arial\" fo:font-size=\"16pt\" fo:color=\"#2266cc\" fo:font-style=\"italic\"/></style:style>"
                "<style:style style:name=\"Italic\"><style:text-properties fo:color=\"#2266cc\" fo:font-style=\"italic\"/></style:style><style:style style:name=\"Bold\"><style:text-properties fo:color=\"#00aa00\" fo:font-weight=\"bold\"/></style:style>"
                "</office:automatic-styles><office:body><office:text><text:p text:style-name=\"A\">a<text:span text:style-name=\"Italic\">b</text:span>c</text:p><text:p text:style-name=\"B\">d<text:span text:style-name=\"Bold\">e</text:span>f</text:p></office:text></office:body></office:document-content>");
        }
        QVERIFY(zipFile(path,members));const auto result=DocumentPreview::read(path,{});QVERIFY(result.error.isEmpty());
        const QString a="background-color:#ffff00;color:#cf321a;font-family:Calibri;font-size:11pt;font-weight:bold;text-decoration:underline;";
        const QString italic="background-color:#ffff00;color:#2266cc;font-family:Calibri;font-size:11pt;font-style:italic;font-weight:bold;text-decoration:underline;";
        const QString b="color:#2266cc;font-family:Arial;font-size:16pt;font-style:italic;",bold="color:#00aa00;font-family:Arial;font-size:16pt;font-style:italic;font-weight:bold;";
        const auto span=[](const QString &style,const QString &text){return "<span style=\""+style+"\">"+text+"</span>";};
        const QString expected="<p style=\"white-space:pre-wrap;"+a+"\">"+span(a,"a")+span(italic,"b")+span(a,"c")+"</p><p style=\"white-space:pre-wrap;"+b+"\">"+span(b,"d")+span(bold,"e")+span(b,"f")+"</p>";
        MarkdownView actual,reference;actual.resize(440,240);reference.resize(actual.size());actual.show();reference.show();QVERIFY(QTest::qWaitForWindowExposed(&actual));QVERIFY(QTest::qWaitForWindowExposed(&reference));actual.setHtml(result.text);reference.setHtml(expected);
        QCOMPARE(actual.toPlainText(),reference.toPlainText());QCOMPARE(actual.document()->documentLayout()->documentSize(),reference.document()->documentLayout()->documentSize());QCOMPARE(actual.viewport()->grab().toImage(),reference.viewport()->grab().toImage());
        for(int position=0;position<actual.document()->characterCount()-1;++position){QTextCursor x(actual.document()),y(reference.document());x.setPosition(position);y.setPosition(position);x.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);y.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);QCOMPARE(x.charFormat(),y.charFormat());}
    }
    void colorMarkupKeepsUnicodeAndPixelsAtScale_data(){
        QTest::addColumn<int>("scale");for(int value:{85,100,105,107,125,150,200})QTest::newRow(qPrintable(QString::number(value)))<<value;
    }
    void colorMarkupKeepsUnicodeAndPixelsAtScale(){
        QFETCH(int,scale);const int saved=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(saved);});Theme::setScalePercent(scale);
        QTemporaryDir root;const auto path=root.filePath("unicode.docx");const auto text=QString::fromUtf16(u"A\u4e2d\u6587\U0001f642 & <> \u0639\u0631\u0628\u064a");const auto escaped=text.toHtmlEscaped();
        const QByteArray body="<w:p><w:r><w:rPr><w:color w:val=\"cf321a\"/></w:rPr><w:t xml:space=\"preserve\">"+escaped.toUtf8()+"</w:t></w:r>"
            "<w:r><w:rPr><w:color w:val=\"2266cc\"/></w:rPr><w:t>Blue</w:t></w:r><w:r><w:t>tail</w:t></w:r></w:p>";
        QVERIFY(zipFile(path,{{"word/document.xml","<w:document xmlns:w=\"urn:w\"><w:body>"+body+"</w:body></w:document>"}}));
        const auto result=DocumentPreview::read(path,{});QVERIFY(result.error.isEmpty());MarkdownView actual,reference;actual.resize(280,180);reference.resize(actual.size());actual.show();reference.show();
        QVERIFY(QTest::qWaitForWindowExposed(&actual));QVERIFY(QTest::qWaitForWindowExposed(&reference));actual.setHtml(result.text);
        reference.setHtml("<p style=\"white-space:pre-wrap;\"><span style=\"color:#cf321a;\">"+escaped+"</span><span style=\"color:#2266cc;\">Blue</span>tail</p>");
        QCOMPARE(actual.toPlainText(),text+"Bluetail");QCOMPARE(actual.toPlainText(),reference.toPlainText());
        QCOMPARE(actual.document()->documentLayout()->documentSize(),reference.document()->documentLayout()->documentSize());QCOMPARE(actual.viewport()->grab().toImage(),reference.viewport()->grab().toImage());
        for(int position=0;position<actual.document()->characterCount()-1;++position){QTextCursor a(actual.document()),b(reference.document());a.setPosition(position);b.setPosition(position);a.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);b.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);QCOMPARE(a.charFormat(),b.charFormat());}
    }
    void mixedRunKindsCloseAndRestoreTheirOwnFormatting_data(){
        QTest::addColumn<QString>("suffix");QTest::newRow("docx")<<QString("docx");QTest::newRow("odt")<<QString("odt");
    }
    void mixedRunKindsCloseAndRestoreTheirOwnFormatting(){
        QFETCH(QString,suffix);QTemporaryDir root;const auto path=root.filePath("mixed."+suffix);
        const QByteArray body="<w:p><w:r><w:rPr><w:color w:val=\"cf321a\"/></w:rPr><w:t>a</w:t></w:r>"
            "<w:r><w:rPr><w:color w:val=\"2266cc\"/><w:b/></w:rPr><w:t>b</w:t></w:r>"
            "<w:r><w:t>c</w:t></w:r><w:r><w:rPr><w:color w:val=\"cf321a\"/></w:rPr><w:t>d</w:t></w:r></w:p>"
            "<w:p><w:r><w:rPr><w:color w:val=\"2266cc\"/></w:rPr><w:t>e</w:t></w:r><w:r><w:t>f</w:t></w:r></w:p>";
        QByteArray xml="<w:document xmlns:w=\"urn:w\"><w:body>"+body+"</w:body></w:document>";
        if(suffix=="odt")xml="<office:document-content xmlns:office=\"urn:office\" xmlns:style=\"urn:style\" xmlns:text=\"urn:text\" xmlns:fo=\"urn:fo\">"
            "<office:automatic-styles><style:style style:name=\"Red\"><style:text-properties fo:color=\"#cf321a\"/></style:style>"
            "<style:style style:name=\"BlueBold\"><style:text-properties fo:color=\"#2266cc\" fo:font-weight=\"bold\"/></style:style>"
            "<style:style style:name=\"Blue\"><style:text-properties fo:color=\"#2266cc\"/></style:style></office:automatic-styles>"
            "<office:body><office:text><text:p><text:span text:style-name=\"Red\">a</text:span><text:span text:style-name=\"BlueBold\">b</text:span>c<text:span text:style-name=\"Red\">d</text:span></text:p>"
            "<text:p><text:span text:style-name=\"Blue\">e</text:span>f</text:p></office:text></office:body></office:document-content>";
        const QByteArray member=suffix=="odt"?"content.xml":"word/document.xml";QVERIFY(zipFile(path,{{member,xml}}));
        const auto result=DocumentPreview::read(path,{});QVERIFY(result.error.isEmpty());QTextDocument actual,reference;actual.setHtml(result.text);
        reference.setHtml("<p style=\"white-space:pre-wrap;\"><span style=\"color:#cf321a;\">a</span>"
            "<span style=\"color:#2266cc;font-weight:bold;\">b</span>c<span style=\"color:#cf321a;\">d</span></p>"
            "<p style=\"white-space:pre-wrap;\"><span style=\"color:#2266cc;\">e</span>f</p>");
        QCOMPARE(actual.toPlainText(),reference.toPlainText());
        for(int position=0;position<actual.characterCount()-1;++position){QTextCursor a(&actual),b(&reference);a.setPosition(position);b.setPosition(position);a.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);b.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);QCOMPARE(a.charFormat(),b.charFormat());}
    }
    void denseColorMarkupPreservesPixelsAndFormatting_data(){
        QTest::addColumn<bool>("inheritedFonts");QTest::newRow("plain")<<false;QTest::newRow("inherited-fonts")<<true;
    }
    void denseColorMarkupPreservesPixelsAndFormatting(){
        QFETCH(bool,inheritedFonts);
        const int saved=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(saved);});Theme::setScalePercent(100);
        const QString fontCss=inheritedFonts?"font-family:Calibri;font-size:11pt;font-style:normal;font-weight:normal;":"";
        QTemporaryDir root;QByteArray body="<w:p>";QString referenceHtml="<p style=\"white-space:pre-wrap;"+fontCss+"\">";
        for(int i=0;i<10000;++i){
            const QByteArray color=i%2?"2266cc":"cf321a";
            body+="<w:r><w:rPr><w:color w:val=\""+color+"\"/></w:rPr><w:t>x</w:t></w:r>";
            referenceHtml+="<span style=\"color:#"+QString::fromLatin1(color)+";"+fontCss+"\">x</span>";
        }
        body+="</w:p>";referenceHtml+="</p>";const auto path=root.filePath("colors.docx");
        Members members{{"word/document.xml","<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>"+body+"</w:body></w:document>"}};
        if(inheritedFonts)members.insert("word/styles.xml","<w:styles xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:docDefaults><w:rPrDefault><w:rPr>"
            "<w:rFonts w:ascii=\"Calibri\"/><w:sz w:val=\"22\"/><w:b w:val=\"0\"/><w:i w:val=\"0\"/></w:rPr></w:rPrDefault></w:docDefaults></w:styles>");
        QVERIFY(zipFile(path,members));
        int prefixes=0;const auto result=DocumentPreview::read(path,{},[&](auto prefix){
            ++prefixes;QTextDocument document;document.setHtml(prefix.text);QCOMPARE(document.toPlainText(),QString(256,'x'));
            QTextCursor cursor(&document);cursor.setPosition(255);cursor.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);QCOMPARE(cursor.charFormat().foreground().color(),QColor("#2266cc"));
        },256);
        QVERIFY(result.error.isEmpty());QCOMPARE(prefixes,1);QVERIFY2(result.text.size()<=300064,"Dense color-only ASCII markup must stay within its reviewed30-units-per-character plus64 framing budget");QJsonArray evidence;
        for(int trial=0;trial<3;++trial){
            MarkdownView actual,reference;actual.resize(700,300);reference.resize(actual.size());actual.show();reference.show();
            QVERIFY(QTest::qWaitForWindowExposed(&actual));QVERIFY(QTest::qWaitForWindowExposed(&reference));
            const auto import=[](MarkdownView &view,const QString &html){QElapsedTimer clock;clock.start();view.setHtml(html);view.document()->documentLayout()->documentSize();return clock.nsecsElapsed()/1000;};
            qint64 nativeUs=0,actualUs=0;
            if(trial%2){actualUs=import(actual,result.text);nativeUs=import(reference,referenceHtml);}else{nativeUs=import(reference,referenceHtml);actualUs=import(actual,result.text);}
            QCOMPARE(actual.toPlainText(),reference.toPlainText());QCOMPARE(actual.document()->documentLayout()->documentSize(),reference.document()->documentLayout()->documentSize());
            QCOMPARE(actual.viewport()->grab().toImage(),reference.viewport()->grab().toImage());
            for(int position:{0,1,9999}){QTextCursor a(actual.document()),b(reference.document());a.setPosition(position);b.setPosition(position);a.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);b.movePosition(QTextCursor::NextCharacter,QTextCursor::KeepAnchor);QCOMPARE(a.charFormat(),b.charFormat());}
            evidence.append(QJsonObject{{"trial",trial},{"nativeUs",nativeUs},{"actualUs",actualUs},{"nativeUnits",referenceHtml.size()},{"actualUnits",result.text.size()}});
        }
        QFile output(QCoreApplication::applicationDirPath()+(inheritedFonts?"/document-preview-colors-inherited.json":"/document-preview-colors.json"));QVERIFY(output.open(QIODevice::WriteOnly));output.write(QJsonDocument(evidence).toJson());
    }
    void namespaceExpansionPreservesTextWithoutRetainingUri(){
        QTemporaryDir root;QJsonArray measurements;
        const QByteArray body="<w:p>"+QByteArray("<w:r><w:t>x</w:t></w:r>").repeated(2000)+"</w:p>";
        for(const auto &uri:{QByteArray("http://schemas.openxmlformats.org/wordprocessingml/2006/main"),QByteArray("urn:")+QByteArray(32768,'n')}){
            const auto path=root.filePath("names.docx");QVERIFY(zipFile(path,{{"word/document.xml","<w:document xmlns:w=\""+uri+"\"><w:body>"+body+"</w:body></w:document>"}}));
            for(int repeat=0;repeat<3;++repeat){
                QElapsedTimer timer;timer.start();const auto result=DocumentPreview::read(path,{});const auto elapsedUs=timer.nsecsElapsed()/1000;
                QVERIFY(result.error.isEmpty());QTextDocument decoded;decoded.setHtml(result.text);QCOMPARE(decoded.toPlainText(),QString(2000,'x'));
                measurements.append(QJsonObject{{"uriBytes",uri.size()},{"repeat",repeat},{"importUs",elapsedUs},{"outputUnits",result.text.size()}});
            }
        }
        QFile output(QCoreApplication::applicationDirPath()+"/document-preview-namespaces.json");QVERIFY(output.open(QIODevice::WriteOnly));output.write(QJsonDocument(measurements).toJson());
    }
    void stressSeparatesImportLayoutAndPaint(){
        QTemporaryDir root;QJsonArray evidence;
        ProcessStatsBackend stats;
        for(const auto &kind:{QString("plain"),QString("markdown"),QString("runs"),QString("paragraphs"),QString("cells"),QString("emptyRows")}){
            const auto path=root.filePath(kind+((kind=="plain"||kind=="markdown")?".txt":".docx"));
            if(kind=="plain"||kind=="markdown"){
                QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));
                file.write(kind=="plain"?QByteArray(20000000,'x'):QByteArray("**a** _b_ [c](https://example.invalid)\n").repeated(2000));
            }else{
                QByteArray body;
                if(kind=="runs")for(int i=0;i<10000;++i)body+="<w:r><w:rPr><w:color w:val=\""+QByteArray::number(i%2?0x2266cc:0xcf321a,16)+"\"/></w:rPr><w:t>x</w:t></w:r>";
                else if(kind=="paragraphs")body=QByteArray("<w:p><w:r><w:t>x</w:t></w:r></w:p>").repeated(10000);
                else if(kind=="cells")body="<w:tbl><w:tr>"+QByteArray("<w:tc><w:p><w:r><w:t>x</w:t></w:r></w:p></w:tc>").repeated(2000)+"</w:tr></w:tbl>";
                else body="<w:tbl>"+QByteArray("<w:tr><w:tc><w:p/></w:tc></w:tr>").repeated(10000)+"</w:tbl>";
                QVERIFY(zipFile(path,{{"word/document.xml","<w:document xmlns:w=\"urn:w\"><w:body>"+body+"</w:body></w:document>"}}));
            }
            QElapsedTimer timer;timer.start();const auto result=DocumentPreview::read(path,{});const auto importUs=timer.nsecsElapsed()/1000;
            QVERIFY2(result.error.isEmpty(),qPrintable(kind+": "+result.error));
            MarkdownView view;view.resize(700,300);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));timer.restart();
            if(result.html)view.setPreviewHtml(result.text);else if(kind=="markdown")view.setMarkdownText(result.text);else view.setPlainText(result.text);
            const auto constructUs=timer.nsecsElapsed()/1000;timer.restart();
            const auto size=view.document()->documentLayout()->documentSize();
            const auto layoutUs=timer.nsecsElapsed()/1000;timer.restart();
            const auto pixels=view.grab();QVERIFY(!pixels.isNull());const auto paintUs=timer.nsecsElapsed()/1000;
            evidence.append(QJsonObject{{"case",kind},{"importUs",importUs},{"constructUs",constructUs},{"layoutUs",layoutUs},{"paintUs",paintUs},{"blocks",view.document()->blockCount()},{"height",size.height()},{"htmlUnits",result.text.size()},{"memory",QJsonObject::fromVariantMap(stats.sample(false,true,false).value("memoryDetails").toMap())}});
        }
        QFile output(QCoreApplication::applicationDirPath()+"/document-preview-stress.json");QVERIFY(output.open(QIODevice::WriteOnly));output.write(QJsonDocument(evidence).toJson());
    }
    void concurrentBurstKeepsOnlyLatestGenerationAndRetires(){
        QTemporaryDir root;QStringList paths;
        for(int i=0;i<2;++i){const auto path=root.filePath(QString::number(i)+".txt");QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));file.write(QByteArray(100000,char('a'+i)));paths.append(path);}
        QList<QObject *> owners;QList<int> completions;
        for(int i=0;i<24;++i){owners.append(new QObject(this));completions.append(0);}
        for(int generation=0;generation<200;++generation)for(int i=0;i<owners.size();++i){
            DocumentPreview::request(owners[i],paths[generation%2],[&,i,generation](auto result){
                QCOMPARE(generation,199);QVERIFY(result.error.isEmpty());QVERIFY(result.text.startsWith('b'));if(result.complete)++completions[i];
            });
            QVERIFY(DocumentPreview::activeRequests()<=2);QVERIFY(DocumentPreview::pendingRequests()<=owners.size());
        }
        QTRY_COMPARE_WITH_TIMEOUT(DocumentPreview::activeRequests()+DocumentPreview::pendingRequests(),0,10000);
        for(int count:completions)QCOMPARE(count,1);
        qDeleteAll(owners);QCOMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
        QTRY_VERIFY(!qApp->findChild<QObject *>("documentPreviewScheduler"));
    }
    void hiddenExpansionDefersAllocationAndReentryRetiresContent(){
        FileBrowser browser;browser.resize(900,650);
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);
        preview->setExpanded(true);QVERIFY(preview->expanded());QVERIFY(!previewText(browser));
        QCOMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
        browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QTRY_VERIFY(previewText(browser));
        browser.hide();QVERIFY(!previewText(browser));QVERIFY(preview->expanded());
        browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));QTRY_VERIFY(previewText(browser));
        preview->setExpanded(false);QTRY_VERIFY(!previewText(browser));
    }
    void officeTextPreservesInheritedColorAndEmphasis_data(){
#ifndef Q_MOC_RUN
        QTest::addColumn<QString>("suffix");QTest::addColumn<QMap<QByteArray,QByteArray>>("members");
        QTest::newRow("docx")<<QString("docx")<<QMap<QByteArray,QByteArray>{
            {"word/styles.xml",R"(<w:styles xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:style w:type="paragraph" w:styleId="Base"><w:rPr><w:color w:val="cf321a"/><w:b/></w:rPr></w:style><w:style w:type="paragraph" w:styleId="Derived"><w:basedOn w:val="Base"/></w:style></w:styles>)"},
            {"word/document.xml",R"(<w:document xmlns:w="http://schemas.openxmlformats.org/wordprocessingml/2006/main"><w:body><w:p><w:pPr><w:pStyle w:val="Derived"/><w:jc w:val="center"/></w:pPr><w:r><w:t>Colored text</w:t></w:r><w:r><w:rPr><w:color w:val="2266cc"/><w:i/></w:rPr><w:t> Blue</w:t></w:r></w:p></w:body></w:document>)"}};
        QTest::newRow("odt")<<QString("odt")<<QMap<QByteArray,QByteArray>{
            {"styles.xml",R"(<office:document-styles xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0" xmlns:style="urn:oasis:names:tc:opendocument:xmlns:style:1.0" xmlns:fo="urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0"><office:styles><style:style style:name="Base" style:family="paragraph"><style:text-properties fo:color="#cf321a" fo:font-weight="bold"/></style:style></office:styles></office:document-styles>)"},
            {"content.xml",R"(<office:document-content xmlns:office="urn:oasis:names:tc:opendocument:xmlns:office:1.0" xmlns:text="urn:oasis:names:tc:opendocument:xmlns:text:1.0" xmlns:style="urn:oasis:names:tc:opendocument:xmlns:style:1.0" xmlns:fo="urn:oasis:names:tc:opendocument:xmlns:xsl-fo-compatible:1.0"><office:automatic-styles><style:style style:name="Derived" style:parent-style-name="Base"/><style:style style:name="Blue"><style:text-properties fo:color="#2266cc" fo:font-style="italic"/></style:style></office:automatic-styles><office:body><office:text><text:p text:style-name="Derived">Colored text<text:span text:style-name="Blue"> Blue</text:span></text:p></office:text></office:body></office:document-content>)"}};
#endif
    }
    void officeTextPreservesInheritedColorAndEmphasis(){
        QFETCH(QString,suffix);QFETCH(Members,members);QTemporaryDir root;const auto path=root.filePath("sample."+suffix);QVERIFY(zipFile(path,members));
        const auto result=DocumentPreview::read(path,{});QVERIFY2(result.error.isEmpty(),qPrintable(result.error));QVERIFY(result.html);
        QTextDocument document;document.setHtml(result.text);QCOMPARE(document.toPlainText(),QString("Colored text Blue"));
        QTextCursor cursor(&document);cursor.setPosition(1);QCOMPARE(cursor.charFormat().foreground().color(),QColor("#cf321a"));QVERIFY(cursor.charFormat().fontWeight()>=QFont::Bold);
        cursor.setPosition(15);QCOMPARE(cursor.charFormat().foreground().color(),QColor("#2266cc"));QVERIFY(cursor.charFormat().fontItalic());
    }
    void boundedTextDoesNotReadTheEntireLargeFile(){
        QTemporaryDir root;QFile file(root.filePath("large.log"));QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray block(1024*1024,'a');for(int i=0;i<20;++i)QCOMPARE(file.write(block),qint64(block.size()));file.close();
        const auto result=DocumentPreview::read(file.fileName(),{});QVERIFY(result.error.isEmpty());
        QCOMPARE(result.text.size(),DocumentPreview::CharacterLimit);QVERIFY(result.truncated);QVERIFY(result.bytesRead<=16384);
    }
    void firstViewportPrefixPublishesBeforeTheRestAndCanCancel(){
        QTemporaryDir root;QFile file(root.filePath("large.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write(QByteArray(100000,'a'));file.close();
        auto cancellation=std::make_shared<std::atomic_bool>(false);int prefixes=0;
        const auto final=DocumentPreview::read(file.fileName(),cancellation,[&](DocumentPreview::Result prefix){
            ++prefixes;QVERIFY(!prefix.complete);QVERIFY(!prefix.truncated);QVERIFY(prefix.text.size()>=256);QVERIFY(prefix.text.size()<10000);QVERIFY(prefix.bytesRead<=2048);cancellation->store(true);
        },256);
        QCOMPARE(prefixes,1);QVERIFY(final.text.isEmpty());
    }
    void officeLargeTextStreamsAndRejectsExternalEntities(){
        QTemporaryDir root;const auto path=root.filePath("large.docx");
        const auto xml=QByteArray("<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body><w:p><w:r><w:t>")+QByteArray(2*1024*1024,'x')+"</w:t></w:r></w:p></w:body></w:document>";
        QVERIFY(zipFile(path,{{"word/document.xml",xml}}));int prefixes=0;
        const auto result=DocumentPreview::read(path,{},[&](DocumentPreview::Result prefix){++prefixes;QVERIFY(!prefix.complete);QTextDocument document;document.setHtml(prefix.text);QVERIFY(document.toPlainText().size()<10000);},256);
        QCOMPARE(prefixes,1);QVERIFY(result.error.isEmpty());QVERIFY(result.truncated);QTextDocument document;document.setHtml(result.text);QCOMPARE(document.toPlainText().size(),10000);
        QVERIFY(zipFile(path,{{"word/document.xml","<!DOCTYPE doc [<!ENTITY attack SYSTEM 'file:///sensitive'>]><doc>&attack;</doc>"}}));
        QVERIFY(!DocumentPreview::read(path,{}).error.isEmpty());
    }
    void repeatedEquivalentOfficeRunsDoNotExpandIntoDuplicateMarkup(){
        QTemporaryDir root;const auto path=root.filePath("formatted.docx");
        const QByteArray run="<w:r><w:rPr><w:b/><w:i/><w:color w:val=\"123456\"/><w:sz w:val=\"22\"/><w:rFonts w:ascii=\"Arial\"/></w:rPr><w:t>x</w:t></w:r>";
        QVERIFY(zipFile(path,{{"word/document.xml",QByteArray("<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body><w:p>")+run.repeated(10001)+"</w:p></w:body></w:document>"}}));
        const auto result=DocumentPreview::read(path,{});QVERIFY2(result.error.isEmpty(),qPrintable(result.error));QVERIFY(result.truncated);QVERIFY(result.text.size()<12000);
        QTextDocument document;document.setHtml(result.text);QCOMPARE(document.toPlainText().size(),10000);
    }
    void officeRejectsDeepXmlAndTreatsFontsAsData(){
        QTemporaryDir root;const auto path=root.filePath("boundaries.docx");
        const QByteArray begin="<w:document xmlns:w=\"http://schemas.openxmlformats.org/wordprocessingml/2006/main\"><w:body>";
        QVERIFY(zipFile(path,{{"word/document.xml",begin+QByteArray("<w:x>").repeated(130)+"text"+QByteArray("</w:x>").repeated(130)+"</w:body></w:document>"}}));
        QVERIFY(!DocumentPreview::read(path,{}).error.isEmpty());
        QVERIFY(zipFile(path,{{"word/document.xml",begin+"<w:p><w:r><w:rPr><w:rFonts w:ascii=\"Arial; color: #ff0000\"/></w:rPr><w:t>Unmodified</w:t></w:r></w:p></w:body></w:document>"}}));
        const auto result=DocumentPreview::read(path,{});QVERIFY(result.error.isEmpty());QVERIFY(!result.text.contains("color: #ff0000"));
        QTextDocument document;document.setHtml(result.text);QCOMPARE(document.toPlainText(),QString("Unmodified"));
    }
    void unicodeScalarLimitPreservesSurrogatePairs(){
        QTemporaryDir root;QFile file(root.filePath("unicode.txt"));QVERIFY(file.open(QIODevice::WriteOnly));
        const auto scalar=QString::fromUcs4(U"\U0001f600");file.write(scalar.repeated(10001).toUtf8());file.close();
        const auto result=DocumentPreview::read(file.fileName(),{});QVERIFY(result.error.isEmpty());QCOMPARE(result.text,scalar.repeated(10000));QVERIFY(result.truncated);
    }
    void cancellationAndBinaryAdmission(){
        QTemporaryDir root;QFile file(root.filePath("binary.exe"));QVERIFY(file.open(QIODevice::WriteOnly));file.write(QByteArray("MZ\0\0",4));file.close();
        QVERIFY(!DocumentPreview::read(file.fileName(),{}).error.isEmpty());
        auto cancel=std::make_shared<std::atomic_bool>(true);const auto result=DocumentPreview::read(file.fileName(),cancel);QVERIFY(result.text.isEmpty());QCOMPARE(result.bytesRead,quint64(0));
    }
    void legacyChineseTextAndUnicodeBoms(){
        QTemporaryDir root;QFile file(root.filePath("legacy.cmd"));QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray::fromHex("d6d0cec4"));file.close();
        QCOMPARE(DocumentPreview::read(file.fileName(),{}).text,QString::fromUtf16(u"\u4e2d\u6587"));
        QVERIFY(file.open(QIODevice::WriteOnly|QIODevice::Truncate));file.write(QByteArray::fromHex("fffe2d4e8765"));file.close();
        QCOMPARE(DocumentPreview::read(file.fileName(),{}).text,QString::fromUtf16(u"\u4e2d\u6587"));
    }
    void textAdmissionIsNotAnExtensionWhitelistAndMalformedTailsAreExplicit(){
        QTemporaryDir root;
        for(const auto *name:{"file.txt","file.log","file.cmd","file.sh","file.py","file.json",".gitignore",".gitattributes","README","unknown.custom"}){
            QFile file(root.filePath(QLatin1String(name)));QVERIFY(file.open(QIODevice::WriteOnly));file.write("first\nsecond\tvalue");file.close();
            const auto result=DocumentPreview::read(file.fileName(),{});QVERIFY2(result.error.isEmpty(),name);QCOMPARE(result.text,QString("first\nsecond\tvalue"));
        }
        QFile malformed(root.filePath("broken.txt"));QVERIFY(malformed.open(QIODevice::WriteOnly));malformed.write(QByteArray::fromHex("e4"));malformed.close();
        QVERIFY(!DocumentPreview::read(malformed.fileName(),{}).error.isEmpty());
    }
    void rapidReplacementRetiresEveryQueuedConsumer(){
        QTemporaryDir root;QFile file(root.filePath("text.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write(QByteArray(100000,'x'));file.close();
        int receipts=0;
        {QObject consumer;for(int i=0;i<1000;++i){DocumentPreview::request(&consumer,file.fileName(),[&](auto){++receipts;});QVERIFY(DocumentPreview::pendingRequests()<=1);QVERIFY(DocumentPreview::activeRequests()<=2);}}
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);QCOMPARE(receipts,0);
    }
    void geometryAnimationResizeAndFooterNeverOverlap(){
        const int savedScale=Theme::scalePercent();const auto restore=qScopeGuard([&]{Theme::setScalePercent(savedScale);});
        FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);
        preview->setRightDocked(false);
        preview->setExpanded(true);QVERIFY(preview->findChild<QVariantAnimation *>());
        QTest::qWait(40);QVERIFY2(preview->findChild<QVariantAnimation *>(),"Child boundary geometry must not cancel its parent's transition");
        QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        auto *surface=browser.window()->findChild<QWidget *>("documentPreviewSurface");QVERIFY(surface);
        auto *boundary=browser.window()->findChild<QWidget *>("documentPreviewResizeBoundary");QVERIFY(boundary);
        const int height=surface->height();const auto press=boundary->rect().center(),global=boundary->mapToGlobal(press);
        QMouseEvent down(QEvent::MouseButtonPress,press,global,Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(boundary,&down);
        QMouseEvent move(QEvent::MouseMove,press-QPoint(0,48),global-QPoint(0,48),Qt::NoButton,Qt::LeftButton,Qt::NoModifier);QApplication::sendEvent(boundary,&move);
        QMouseEvent up(QEvent::MouseButtonRelease,press-QPoint(0,48),global-QPoint(0,48),Qt::LeftButton,Qt::NoButton,Qt::NoModifier);QApplication::sendEvent(boundary,&up);
        QVERIFY(surface->height()>height);
        for(int scale:{85,100,105,107,125,150,200})for(int width:{480,760,1100}){
            Theme::setScalePercent(scale);browser.resize(width,800);QTest::qWait(5);
            auto *card=surface->parentWidget();const auto bounds=[&](QWidget *widget){return QRect(widget->mapTo(card,QPoint()),widget->size());};
            auto *toggle=browser.window()->findChild<QWidget *>("documentPreviewToggle");auto *zoom=browser.window()->findChild<QWidget *>("browserZoom");auto *modes=browser.window()->findChild<QWidget *>("browserModes");
            QVERIFY(toggle);QVERIFY(zoom);QVERIFY(modes);QVERIFY(card->rect().contains(bounds(toggle)));
            QVERIFY2(!bounds(toggle).intersects(bounds(zoom)),"Preview activation must reserve a real footer layout slot");
            QVERIFY(!bounds(toggle).intersects(bounds(modes)));
            QVERIFY(card->rect().contains(surface->geometry()));
        }
        preview->setRightDocked(true);QTRY_VERIFY(!preview->findChild<QVariantAnimation *>());
        auto *lock=browser.window()->findChild<QWidget *>("documentPreviewLock");auto *view=previewText(browser);QVERIFY(lock);QVERIFY(view);
        QCOMPARE(lock->parentWidget(),surface);QVERIFY(QRect(view->viewport()->mapTo(surface,QPoint()),view->viewport()->size()).contains(lock->geometry()));
        preview->setExpanded(false);QTRY_VERIFY(!previewText(browser));QVERIFY(!preview->findChild<QVariantAnimation *>());
    }
    void realHostsPreviewChurnAndRetirement(){
        QTemporaryDir root;QFile file(root.filePath("document.md"));QVERIFY(file.open(QIODevice::WriteOnly));file.write((QString("# Preview\n\n")+QString("Text ").repeated(3000)).toUtf8());file.close();
        const auto officePath=root.filePath("document.docx");
        QVERIFY(denseOffice(officePath));
        const auto imagePath=root.filePath("picture.png");QImage fixture(1800,900,QImage::Format_RGB32);fixture.fill(Qt::blue);QVERIFY(fixture.save(imagePath));fixture={};
        RuntimePaths::settings().setValue("performance/autoTrimMemory",false);
        TemplateWindow host;host.resize(1000,740);host.restoreNavigation();host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *page=host.findChild<FilesPage *>();QVERIFY(page);auto *browser=page->browser();QVERIFY(browser);
        QVERIFY(browser->navigate(root.path()));QTRY_VERIFY(browser->settleRestoration());browser->selectIds({file.fileName()});
        auto *preview=browser->window()->findChild<FileDocumentPreview *>();QVERIFY(preview);
        ProcessStatsBackend stats;QJsonArray samples;
        const auto record=[&](const char *stage){auto values=stats.sample(false,true,false).value("memoryDetails").toMap();values["stage"]=QLatin1String(stage);values["widgets"]=QApplication::allWidgets().size();values["activeReads"]=DocumentPreview::activeRequests();values["pendingReads"]=DocumentPreview::pendingRequests();samples.append(QJsonObject::fromVariantMap(values));};
        record("cold_collapsed");
        for(int cycle=0;cycle<60;++cycle){
            QElapsedTimer phase;phase.start();if(cycle<4)qInfo()<<"preview-cycle"<<cycle<<"select";
            browser->selectIds({cycle%4<2?file.fileName():officePath});
            if(cycle<4)qInfo()<<"preview-cycle"<<cycle<<"selected-ms"<<phase.elapsed();
            QElapsedTimer clock;clock.start();preview->setExpanded(true);QTRY_VERIFY(previewText(*browser)&&previewText(*browser)->toPlainText().size()>=9900);QVERIFY(clock.elapsed()<1500);
            if(cycle<4)qInfo()<<"preview-cycle"<<cycle<<"content-ms"<<phase.elapsed();
            preview->setRightDocked(cycle%2);QTest::qWait(180);
            if(cycle<4)qInfo()<<"preview-cycle"<<cycle<<"placement-ms"<<phase.elapsed();
            if(cycle==0){host.grab().save(QCoreApplication::applicationDirPath()+"/document-preview-bottom.png");record("first_expanded");}
            if(cycle==1){host.grab().save(QCoreApplication::applicationDirPath()+"/document-preview-right.png");record("right_expanded");}
            preview->setExpanded(false);QTRY_VERIFY(!previewText(*browser));QTRY_COMPARE(DocumentPreview::activeRequests(),0);
            if(cycle<4)qInfo()<<"preview-cycle"<<cycle<<"retired-ms"<<phase.elapsed();
            if(cycle==0)record("first_retired");
            if(cycle%10==9)record("churn_retired");
        }
        record("single_window_churn_retired");
        const auto hasImage=[](FileBrowser *target){auto *image=dynamic_cast<ImageView *>(target->window()->findChild<QWidget *>("documentPreviewImage"));return image&&!image->image().isNull();};
        for(int cycle=0;cycle<24;++cycle){
            browser->selectIds({imagePath});preview->setExpanded(true);QTRY_VERIFY(hasImage(browser));
            if(cycle==0)record("image_expanded");QVERIFY(!host.grab().isNull());
            browser->selectIds({officePath});QTRY_VERIFY(previewText(*browser)&&previewText(*browser)->toPlainText().size()>=9900);
            browser->selectIds({imagePath});QTRY_VERIFY(hasImage(browser));
            preview->setExpanded(false);QTRY_VERIFY(!hasImage(browser));QTRY_COMPARE(DocumentPreview::activeRequests(),0);
            if(cycle%8==7)record("image_churn_retired");
        }
        auto *children=ChildWindowHost::forOwner(&host);FileBrowser *childBrowser=nullptr;
        auto *child=children->open("document-preview-fixture","Preview",[&]{auto *content=new FilesPage(nullptr,nullptr,true);childBrowser=content->browser();return content;},QSize(670,510));
        QVERIFY(child);QVERIFY(childBrowser);QVERIFY(QTest::qWaitForWindowExposed(child));QVERIFY(childBrowser->navigate(root.path()));QTRY_VERIFY(childBrowser->settleRestoration());childBrowser->selectIds({file.fileName()});
        auto *childPreview=childBrowser->findChild<FileDocumentPreview *>();QVERIFY(childPreview);childPreview->setExpanded(true);browser->selectIds({file.fileName()});preview->setExpanded(true);
        QTRY_VERIFY(previewText(*childBrowser)&&previewText(*childBrowser)->toPlainText().size()>=9900);
        QTRY_VERIFY(previewText(*browser)&&previewText(*browser)->toPlainText().size()>=9900);record("mixed_windows_expanded");
        browser->selectIds({imagePath});childBrowser->selectIds({imagePath});QTRY_VERIFY(hasImage(browser)&&hasImage(childBrowser));record("mixed_windows_images");
        QPointer<QWidget> retiredChild(child);QPointer<QWidget> retiredToggle=child->findChild<QWidget *>("documentPreviewToggle");QPointer<QObject> retiredPreview=childPreview;
        QVERIFY(retiredToggle);child->close();QTRY_VERIFY(retiredChild.isNull());QVERIFY(retiredPreview.isNull());QVERIFY(retiredToggle.isNull());
        preview->setExpanded(false);QTRY_VERIFY(!previewText(*browser));QTRY_COMPARE(DocumentPreview::activeRequests(),0);record("mixed_windows_retired");
        QFile evidence(QCoreApplication::applicationDirPath()+"/document-preview-memory.json");QVERIFY(evidence.open(QIODevice::WriteOnly));evidence.write(QJsonDocument(samples).toJson());
    }
    void previewOwnsOnlyExpandedContentAndLockFreezesSelection(){
        QTemporaryDir root;QFile file(root.filePath("first.txt"));QVERIFY(file.open(QIODevice::WriteOnly));file.write("first");file.close();
        QFile second(root.filePath("second.md"));QVERIFY(second.open(QIODevice::WriteOnly));second.write("**second**");second.close();
        FileBrowser browser;browser.resize(900,650);browser.show();QVERIFY(browser.navigate(root.path()));QTRY_VERIFY(browser.settleRestoration());
        auto *preview=browser.window()->findChild<FileDocumentPreview *>();QVERIFY(preview);QVERIFY(!previewText(browser));
        browser.selectIds({file.fileName()});preview->setExpanded(true);
        QTRY_VERIFY(previewText(browser));
        auto *view=previewText(browser);QTRY_COMPARE(view->toPlainText(),QString("first"));
        preview->setLocked(true);browser.selectIds({second.fileName()});QTest::qWait(30);QCOMPARE(view->toPlainText(),QString("first"));
        preview->setLocked(false);QTRY_COMPARE(view->toPlainText(),QString("second"));
        preview->setRightDocked(true);QTest::qWait(190);QVERIFY(preview->rightDocked());
        preview->setExpanded(false);QTRY_VERIFY(!previewText(browser));
        QTRY_COMPARE(DocumentPreview::activeRequests(),0);QCOMPARE(DocumentPreview::pendingRequests(),0);
        for(int i=0;i<10;++i){preview->setExpanded(true);preview->setExpanded(false);}
        QTRY_VERIFY(!previewText(browser));QTRY_COMPARE(DocumentPreview::activeRequests(),0);
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(DocumentPreviewTests)
#include "document_preview_test.moc"
