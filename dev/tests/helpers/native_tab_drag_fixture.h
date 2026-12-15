#pragma once

#include <QtTest>
#include <QAbstractItemView>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QDropEvent>
#include <QMouseEvent>
#include <QSaveFile>
#include <QTemporaryDir>
#include <functional>
#include "runtime/runtime_paths.h"
#include "ui/controls/file_browser.h"
#include "ui/controls/title_tab_bar.h"
#include "ui/controls/file_tree.h"
#include "ui/delegates/file_delegate.h"
#include "ui/models/local_files.h"
#include "ui/windows/template_window.h"
#include "ui/windows/window_folder_tabs.h"

class NativeTabDragTrace final:public QObject {
public:
    NativeTabDragTrace(QObject *source,TitleTabBar *target,WindowFolderTabs *tabs,QString path):m_source(source),m_target(target),m_tabs(tabs),m_path(std::move(path)){}
    void setPublish(std::function<void()> publish){m_publish=std::move(publish);}
    bool eventFilter(QObject *object,QEvent *event)override{
        if(object!=m_source&&object!=m_target)return false;
        if(object==m_source&&event->type()==QEvent::DragEnter&&m_publish)m_publish();
        switch(event->type()){
        case QEvent::MouseButtonPress:case QEvent::MouseButtonRelease:case QEvent::MouseMove:
        case QEvent::DragEnter:case QEvent::DragMove:case QEvent::DragLeave:case QEvent::Drop:break;
        default:return false;
        }
        QFile output(m_path);if(output.open(QIODevice::WriteOnly|QIODevice::Append)){
            QVariantMap record{{"object",object==m_source?"source":"tab"},{"type",int(event->type())}};
            if(event->type()==QEvent::DragEnter||event->type()==QEvent::DragMove||event->type()==QEvent::Drop){
                const auto *drop=static_cast<QDropEvent *>(event);record.insert("x",drop->position().x());record.insert("y",drop->position().y());
                record.insert("proposed",int(drop->proposedAction()));record.insert("possible",int(drop->possibleActions()));
                if(object==m_target){for(int i=0;i<m_tabs->count();++i)if(m_target->tabRect(i).contains(drop->position().toPoint())){record.insert("tab",i);record.insert("directory",m_tabs->stateAt(i).directory);break;}}
            }
            output.write(QJsonDocument::fromVariant(record).toJson(QJsonDocument::Compact));output.write("\n");
        }
        return false;
    }
private:QObject *m_source;TitleTabBar *m_target;WindowFolderTabs *m_tabs;QString m_path;std::function<void()> m_publish;
};

inline void runNativeQuickTabDragFixture(){
#ifdef Q_OS_WIN
        QSKIP("Owned X11 native input fixture");
#else
        const auto ready=qEnvironmentVariable("FRAME_NATIVE_TAB_DRAG_READY"),done=qEnvironmentVariable("FRAME_NATIVE_TAB_DRAG_DONE");
        if(ready.isEmpty()||done.isEmpty())QSKIP("Explicit owned-desktop fixture required");
        QTemporaryDir files;QVERIFY(files.isValid());QDir root(files.path());QVERIFY(root.mkdir("Source"));QVERIFY(root.mkdir("Destination"));
        const auto source=root.filePath("Source/item.txt"),destination=root.filePath("Destination/item.txt");QFile item(source);QVERIFY(item.open(QIODevice::WriteOnly));item.write("native drag");item.close();
        TemplateWindow from,to;from.resize(560,620);to.resize(560,620);from.move(20,30);to.move(650,30);from.show();to.show();
        QVERIFY(QTest::qWaitForWindowExposed(&from));QVERIFY(QTest::qWaitForWindowExposed(&to));
        auto *sourceBrowser=from.findChild<FileBrowser *>(),*targetBrowser=to.findChild<FileBrowser *>();QVERIFY(sourceBrowser&&targetBrowser);
        QVERIFY(sourceBrowser->navigate(root.filePath("Source")));QVERIFY(targetBrowser->navigate(root.filePath("Source")));
        QTRY_VERIFY_WITH_TIMEOUT(sourceBrowser->localFiles()->isDirectoryLoaded(root.filePath("Source")),10000);
        QTRY_COMPARE_WITH_TIMEOUT(LocalFiles::pathIdentity(targetBrowser->directory()),LocalFiles::pathIdentity(root.filePath("Source")),10000);
        auto *tabs=WindowFolderTabs::forBrowser(targetBrowser);QVERIFY(tabs);QVERIFY(tabs->open(root.filePath("Destination")));QTRY_COMPARE(tabs->currentIndex(),1);tabs->activate(0);QTRY_COMPARE(tabs->currentIndex(),0);
        auto *view=sourceBrowser->activeView();auto *bar=tabs->bar();QVERIFY(view&&bar&&bar->isVisible());
        QTRY_COMPARE(view->model()->rowCount(view->rootIndex()),1);const auto row=view->model()->index(0,view->property("fileNameColumn").toInt(),view->rootIndex());
        NativeTabDragTrace trace(view->viewport(),bar,tabs,ready+QStringLiteral(".events"));qApp->installEventFilter(&trace);
        const auto rect=view->visualRect(row);QPoint dragPoint(-1,-1);
        for(int x=rect.left();x<=rect.right();++x){const QPoint candidate(x,rect.center().y());
            if(!FileDelegate::contentHit(view,candidate)||FileDelegate::selectionIndicatorRect(view,row).contains(candidate))continue;
            if(auto *tree=qobject_cast<FileTree *>(view);tree&&FileDelegate::disclosureRect(tree,row).contains(candidate))continue;
            dragPoint=candidate;break;
        }
        QVERIFY2(dragPoint.x()>=0,"Fixture must press actual row content, not selection whitespace");
        const auto point=[](QPoint p){return QVariantList{p.x(),p.y()};};
        const auto publish=[&]{const QVariantMap geometry{{"source",source},{"destination",destination},{"row",point(view->viewport()->mapToGlobal(dragPoint))},
            {"sourceTab",point(bar->mapToGlobal(bar->tabRect(0).center()))},{"destinationTab",point(bar->mapToGlobal(bar->tabRect(1).center()))}};
            QSaveFile output(ready);if(output.open(QIODevice::WriteOnly)){output.write(QJsonDocument::fromVariant(geometry).toJson(QJsonDocument::Compact));output.commit();}};
        trace.setPublish(publish);publish();
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(done),30000);
#endif
    }
