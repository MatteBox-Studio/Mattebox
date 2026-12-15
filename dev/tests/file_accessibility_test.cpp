#include <QtTest>
#include <QAccessible>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLineEdit>
#include <QTextCursor>
#include <QJsonDocument>
#include <QScopeGuard>
#include <QStandardItemModel>
#include <QTemporaryDir>
#include <QTreeView>
#include <future>
#include "ui/controls/file_browser.h"
#include "ui/controls/file_tree.h"
#include "ui/controls/wrapped_text_input.h"
#include "ui/models/file_hierarchy.h"
#include "ui/models/file_model.h"
#include "ui/models/local_files.h"
#include "runtime/file_operations.h"
#include "runtime/runtime_paths.h"
#include "helpers/thumbnail_memory_evidence.h"
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <wrl/client.h>
#include <uiautomation.h>
#endif

class FileAccessibilityTests final:public QObject {
    Q_OBJECT
    QTemporaryDir m_settings;
    static QString name(int number){return QString("Item-%1").arg(number,3,10,QChar('0'));}
    static void write(const QString &path,const QByteArray &bytes){QFile file(path);QVERIFY(file.open(QIODevice::WriteOnly));QCOMPARE(file.write(bytes),bytes.size());}
private slots:
    void initTestCase(){QVERIFY(m_settings.isValid());QVERIFY(RuntimePaths::initialize(m_settings.path(),false));}
    void renameSelectsOnlyTheFileBaseInEveryView(){
        QTemporaryDir files;QVERIFY(files.isValid());QVERIFY(QDir(files.path()).mkdir("folder.txt"));
        for(const auto &name:{"report0.txt","report1.txt","report2.txt","archive.tar.gz","README",".profile"})
            write(files.filePath(name),"content");
        FileBrowser browser;browser.resize(1000,700);browser.show();QVERIFY(QTest::qWaitForWindowExposed(&browser));
        QVERIFY(browser.navigate(files.path()));QTRY_VERIFY(browser.settleRestoration());
        int number=0;
        for(auto mode:{FileBrowser::Mode::Details,FileBrowser::Mode::Tree,FileBrowser::Mode::Tiles}){
            browser.setMode(mode);QTRY_VERIFY(browser.settleRestoration());auto *view=browser.activeView();
            const auto report=QString("report%1.txt").arg(number);
            const QList<QPair<QString,QString>> cases{{report,QString("report%1").arg(number)},
                {"archive.tar.gz","archive.tar"},{"README","README"},{".profile",".profile"},{"folder.txt","folder.txt"}};
            for(const auto &item:cases){
                const auto path=files.filePath(item.first);QTRY_VERIFY(browser.localFiles()->index(path).isValid());
                browser.selectIds({path});browser.renameSelected();
                QLineEdit *line=nullptr;WrappedTextInput *wrapped=nullptr;
                QTRY_VERIFY((line=view->findChild<QLineEdit *>())||(wrapped=view->findChild<WrappedTextInput *>()));
                QWidget *editor=line?static_cast<QWidget *>(line):static_cast<QWidget *>(wrapped);
                const auto selected=line?line->selectedText():wrapped->textCursor().selectedText();QCOMPARE(selected,item.second);
                if(item.first==report){
                    QTest::keyClicks(editor,"renamed");QTest::keyClick(editor,Qt::Key_Return);
                    QTRY_VERIFY(QFileInfo::exists(files.filePath("renamed.txt")));QVERIFY(!QFileInfo::exists(path));
                    QVERIFY(QFile::rename(files.filePath("renamed.txt"),path));
                }else QTest::keyClick(editor,Qt::Key_Escape);
                QTRY_VERIFY(!view->findChild<QLineEdit *>()&&!view->findChild<WrappedTextInput *>());
            }
            ++number;
        }
    }
    void nativeUiaSiblingTraversalTerminatesAfterTreeReorder_data(){
        QTest::addColumn<bool>("filesystem");QTest::newRow("synthetic")<<false;QTest::newRow("filesystem")<<true;
    }
    void nativeUiaSiblingTraversalTerminatesAfterTreeReorder(){
#ifndef Q_OS_WIN
        QSKIP("Windows native UIA provider route");
#else
        QFETCH(bool,filesystem);
        const auto trace=[&](const char *stage,int number,QVariantMap state=QVariantMap{}){
            const auto path=qEnvironmentVariable("FRAME_UIA_TRACE");if(path.isEmpty())return;
            state.insert("stage",QString::fromLatin1(stage));state.insert("number",number);
            QFile output(path);if(output.open(QIODevice::WriteOnly|QIODevice::Append))output.write(QJsonDocument::fromVariant(state).toJson(QJsonDocument::Compact)+'\n');
        };trace("start",int(filesystem));
        const bool wasActive=QAccessible::isActive();QAccessible::setActive(true);
        const auto restoreAccessibility=qScopeGuard([wasActive]{QAccessible::setActive(wasActive);});
        QStandardItemModel source;source.setColumnCount(4);
        for(int row=0;row<40;++row){
            auto *item=new QStandardItem(QString("Item %1").arg(row));source.appendRow(item);item->setColumnCount(4);
            item->appendRow(new QStandardItem("Nested"));
        }
        FileViewFilter projection;projection.setSourceModel(&source);projection.setProperty("fileNameColumn",0);
        FileTree view(&projection);view.resize(700,450);view.show();QVERIFY(QTest::qWaitForWindowExposed(&view));view.expandAll();view.doItemsLayout();
        for(int row:{0,4,8}){
            const auto parent=projection.index(row,0);
            view.selectionModel()->select(parent,QItemSelectionModel::Select|QItemSelectionModel::Rows);
            view.selectionModel()->select(projection.index(0,0,parent),QItemSelectionModel::Select|QItemSelectionModel::Rows);
        }
        auto *accessible=QAccessible::queryAccessibleInterface(&view);QVERIFY(accessible);
        for(int i=0;i<accessible->childCount();++i)QVERIFY(accessible->child(i));
        // Renaming a selected row changes its sorted slot while native clients
        // may still retain the old accessible cell and selection identities.
        for(int row:{0,4,8})QVERIFY(source.setData(source.index(row,0),QString("Renamed %1").arg(40-row)));
        projection.sort(0,Qt::DescendingOrder);view.doItemsLayout();
        QTemporaryDir directory;std::unique_ptr<FileBrowser> browser;QTreeView *tested=&view;
        trace("fixture",int(filesystem));
        if(filesystem){
            for(int row=0;row<40;++row){QVERIFY(QDir(directory.path()).mkdir(name(row)));write(directory.filePath(name(row)+"/child.txt"),"fixture");}
            browser=std::make_unique<FileBrowser>();browser->setMode(FileBrowser::Mode::Tree);browser->resize(700,450);browser->show();
            QVERIFY(QTest::qWaitForWindowExposed(browser.get()));QVERIFY(browser->navigate(directory.path()));QTRY_VERIFY(browser->settleRestoration());
            tested=qobject_cast<QTreeView *>(browser->activeView());QVERIFY(tested);
            QTRY_COMPARE(tested->model()->rowCount(tested->rootIndex()),40);
            for(int row=0;row<40;++row){const auto path=directory.filePath(name(row));browser->localFiles()->fetchMore(browser->localFiles()->index(path));QTRY_VERIFY2(browser->localFiles()->isDirectoryLoaded(path),QJsonDocument::fromVariant(browser->localFiles()->synchronizationState()).toJson(QJsonDocument::Compact).constData());if(row%8==0)trace("loaded",row);}
        }
        QString renamedPath=directory.filePath(name(0));
        const auto handle=reinterpret_cast<HWND>(tested->winId());
        struct Result {HRESULT status=E_FAIL;int visited=0,selected=0;bool cycle=false;QSet<QString> names;};
        ThumbnailMemoryEvidence memory;ProcessStatsBackend stats;double warmedPrivate=0,maximumPrivate=0;
        for(int round=0;round<48;++round){
        if(browser)trace("round",round,browser->localFiles()->synchronizationState());
        // Retain selected persistent indices across rename, sort and repeated
        // native client discovery. Warm-up is excluded from retained growth.
        QVERIFY(source.setData(source.index(round%40,0),QString("Round %1").arg(round)));
        projection.sort(0,round%2?Qt::AscendingOrder:Qt::DescendingOrder);
        if(round%3==0)view.collapseAll();else view.expandAll();
        view.doItemsLayout();memory.mark("native_uia_traversal",round);
        if(browser){
            if(round%6==0){
                const auto nextName=QString("Renamed-%1").arg(round),nextPath=directory.filePath(nextName);
                QSignalSpy renamed(FileOperations::instance(),&FileOperations::finished);
                const auto job=FileOperations::instance()->rename(renamedPath,nextName);QVERIFY(job);
                QTRY_VERIFY(!renamed.isEmpty());QVERIFY(renamed.last()[1].toBool());renamedPath=nextPath;
                QTRY_VERIFY(browser->localFiles()->index(nextPath).isValid());
            }
            auto *model=tested->model();const auto root=tested->rootIndex();
            if(round%3==0)tested->collapseAll();else tested->expandAll();
            model->sort(0,round%2?Qt::AscendingOrder:Qt::DescendingOrder);
            tested->selectionModel()->clearSelection();
            for(int row:{0,4,8}){
                const auto parent=model->index(row,0,root);tested->selectionModel()->select(parent,QItemSelectionModel::Select|QItemSelectionModel::Rows);
                if(round%3!=0){
                    const auto path=parent.data(FileModel::IdentityRole).toString();browser->localFiles()->fetchMore(browser->localFiles()->index(path));
                    QTRY_VERIFY(browser->localFiles()->isDirectoryLoaded(path));
                    QTRY_VERIFY(model->index(0,0,parent).isValid());
                    tested->selectionModel()->select(model->index(0,0,parent),QItemSelectionModel::Select|QItemSelectionModel::Rows);
                }
            }
            tested->doItemsLayout();
        }
        if(browser)trace("before-sync",round,browser->localFiles()->synchronizationState());
        if(browser){bool synchronized=false;QVERIFY(browser->localFiles()->whenSynchronized(this,[&]{synchronized=true;}));QTRY_VERIFY2(synchronized,QJsonDocument::fromVariant(browser->localFiles()->synchronizationState()).toJson(QJsonDocument::Compact).constData());}
        QCoreApplication::processEvents();tested->doItemsLayout();
        auto *nativeAccessible=QAccessible::queryAccessibleInterface(tested);QVERIFY(nativeAccessible);
        QSet<QString> visibleRows;
        for(int slot=0;slot<nativeAccessible->childCount();++slot){
            auto *child=nativeAccessible->child(slot);QVERIFY(child);QCOMPARE(nativeAccessible->indexOfChild(child),slot);
            if(!child->state().invisible&&child->role()==QAccessible::TreeItem&&child->tableCellInterface()->columnIndex()==0)visibleRows.insert(child->text(QAccessible::Name));
        }
        QVERIFY(!visibleRows.isEmpty());
        auto future=std::async(std::launch::async,[handle]{
            Result result;const auto initialized=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
            if(FAILED(initialized)){result.status=initialized;return result;}
            const auto cleanup=qScopeGuard([]{CoUninitialize();});using Microsoft::WRL::ComPtr;
            ComPtr<IUIAutomation> automation;
            result.status=CoCreateInstance(__uuidof(CUIAutomation),nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(automation.GetAddressOf()));if(FAILED(result.status))return result;
            ComPtr<IUIAutomation2> timed;if(SUCCEEDED(automation.As(&timed))){timed->put_ConnectionTimeout(1000);timed->put_TransactionTimeout(1000);}
            ComPtr<IUIAutomationElement> root,current;ComPtr<IUIAutomationTreeWalker> walker;
            result.status=automation->ElementFromHandle(handle,root.GetAddressOf());if(FAILED(result.status))return result;
            ComPtr<IUIAutomationSelectionPattern> selection;ComPtr<IUIAutomationElementArray> selected;
            result.status=root->GetCurrentPatternAs(UIA_SelectionPatternId,IID_PPV_ARGS(selection.GetAddressOf()));if(FAILED(result.status))return result;
            result.status=selection->GetCurrentSelection(selected.GetAddressOf());if(FAILED(result.status))return result;
            result.status=selected->get_Length(&result.selected);if(FAILED(result.status))return result;
            result.status=automation->get_RawViewWalker(walker.GetAddressOf());if(FAILED(result.status))return result;
            result.status=walker->GetFirstChildElement(root.Get(),current.GetAddressOf());
            QSet<QByteArray> seen;
            while(SUCCEEDED(result.status)&&current&&result.visited<2048){
                SAFEARRAY *id=nullptr;result.status=current->GetRuntimeId(&id);if(FAILED(result.status)||!id)break;
                const auto destroy=qScopeGuard([&]{SafeArrayDestroy(id);});LONG lower=0,upper=-1;void *data=nullptr;
                if(FAILED(SafeArrayGetLBound(id,1,&lower))||FAILED(SafeArrayGetUBound(id,1,&upper))||upper<lower||upper-lower>32||FAILED(SafeArrayAccessData(id,&data))){result.status=E_INVALIDARG;break;}
                const QByteArray key(static_cast<const char *>(data),(upper-lower+1)*sizeof(LONG));SafeArrayUnaccessData(id);
                BSTR name=nullptr;if(SUCCEEDED(current->get_CurrentName(&name))&&name)result.names.insert(QString::fromWCharArray(name,SysStringLen(name)));if(name)SysFreeString(name);
                if(seen.contains(key)){result.cycle=true;break;}seen.insert(key);++result.visited;
                ComPtr<IUIAutomationElement> next;result.status=walker->GetNextSiblingElement(current.Get(),next.GetAddressOf());current=std::move(next);
            }
            if(current&&result.visited>=2048)result.cycle=true;
            return result;
        });
        QTRY_VERIFY_WITH_TIMEOUT(future.wait_for(std::chrono::milliseconds(0))==std::future_status::ready,10000);
        const auto result=future.get();QVERIFY2(SUCCEEDED(result.status),qPrintable(QString::number(quint32(result.status),16)));
        QVERIFY(!result.cycle);QVERIFY(result.visited<2048);QVERIFY(result.selected>=3);
        // UIA may also expose native HWND/header providers outside Qt's cell
        // list. Check actual visible row identities, not an assumed total.
        for(const auto &name:visibleRows)QVERIFY2(result.names.contains(name),qPrintable(QString("Missing visible row %1 round=%2 visited=%3").arg(name).arg(round).arg(result.visited)));
        const auto privateMiB=stats.sample(false,true,false).value("memoryDetails").toMap().value("private").toDouble();
        QVERIFY(privateMiB>0);if(round==7)warmedPrivate=privateMiB;
        if(round>=8)maximumPrivate=qMax(maximumPrivate,privateMiB);
        }
        qInfo("Native UIA 48 topology/traversal cycles: warmed private=%.3f MiB, maximum=%.3f MiB",warmedPrivate,maximumPrivate);
        QVERIFY2(maximumPrivate-warmedPrivate<16.,"Native accessibility traversal retained more than 16 MiB after warm-up");
        const auto output=qEnvironmentVariable("FRAME_UIA_MEMORY_EVIDENCE");
        if(!output.isEmpty())QVERIFY(memory.write(output+(filesystem?"-filesystem.json":"-synthetic.json")));
#endif
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(FileAccessibilityTests)
#include "file_accessibility_test.moc"
