#include <QtTest>
#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QMimeData>
#include <QTemporaryDir>
#include <QDir>
#include "imported/runtime_smoke_input.h"
#include "runtime/runtime_paths.h"
#include "ui/controls/selectable_label.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/app_toast.h"
#include "ui/windows/template_window.h"
#include "ui/theme/theme.h"

class SelectableTextTest final : public QObject {
    Q_OBJECT
    QTemporaryDir m_root;
    RuntimeSmokeInput m_input{false};
    void clickAction(AppMenu *menu,QAction *action){
        const auto point=menu->actionGeometry(action).center();
        m_input.mouse(menu->windowHandle(),QEvent::MouseMove,point);
        m_input.mouse(menu->windowHandle(),QEvent::MouseButtonPress,point,Qt::LeftButton,Qt::LeftButton);
        m_input.mouse(menu->windowHandle(),QEvent::MouseButtonRelease,point,Qt::LeftButton);
    }
    AppMenu *open(QLabel *label,QContextMenuEvent::Reason reason){
        auto *window=label->window();m_input.activate(window->windowHandle());
        if(reason==QContextMenuEvent::Mouse){
            const auto point=label->mapTo(window,label->rect().center());
            m_input.mouse(window->windowHandle(),QEvent::MouseMove,point);
            m_input.mouse(window->windowHandle(),QEvent::MouseButtonPress,point,Qt::RightButton,Qt::RightButton);
            m_input.mouse(window->windowHandle(),QEvent::MouseButtonRelease,point,Qt::RightButton);
        }else label->setFocus(Qt::OtherFocusReason);
        QContextMenuEvent event(reason,label->rect().center(),label->mapToGlobal(label->rect().center()));
        QApplication::sendEvent(label,&event);
        auto *menu=dynamic_cast<AppMenu *>(QApplication::activePopupWidget());
        return menu&&QTest::qWaitForWindowExposed(menu)?menu:nullptr;
    }
private slots:
    void initTestCase(){QVERIFY(m_root.isValid());QVERIFY(RuntimePaths::initialize(m_root.path(),false));}
    void cleanup(){Theme::setScalePercent(100);Theme::setDark(false);QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);}
    void onDemandSelectionPreservesNativeDragAndMenu(){
        SelectableLabel label(QString::fromUtf16(u"\u6309\u9700\u9009\u62e9\u6587\u5b57"),nullptr,false,true);
        label.resize(260,60);label.show();QVERIFY(QTest::qWaitForWindowExposed(&label));
        QVERIFY(!(label.textInteractionFlags()&Qt::TextSelectableByMouse));
        m_input.mouse(label.windowHandle(),QEvent::MouseMove,QPoint(12,30));
        m_input.mouse(label.windowHandle(),QEvent::MouseButtonPress,QPoint(12,30),Qt::LeftButton,Qt::LeftButton);
        QVERIFY(label.textInteractionFlags()&Qt::TextSelectableByMouse);
        m_input.mouse(label.windowHandle(),QEvent::MouseMove,QPoint(200,30),Qt::NoButton,Qt::LeftButton);
        m_input.mouse(label.windowHandle(),QEvent::MouseButtonRelease,QPoint(200,30),Qt::LeftButton);
        QVERIFY(!label.selectedText().isEmpty());
        label.setSelection(0,0);auto *menu=open(&label,QContextMenuEvent::Keyboard);QVERIFY(menu);
        auto *all=menu->findChild<QAction *>("textSelectAll");QVERIFY(all);clickAction(menu,all);
        QTRY_COMPARE(label.selectedText(),label.text());
    }
    void allRealLabelEntriesUseSharedMenus_data(){
        QTest::addColumn<bool>("night");QTest::addColumn<int>("scale");
        for(bool night:{false,true})for(int scale:{85,100,150,200})
            QTest::newRow(qPrintable(QString("%1-%2").arg(night).arg(scale)))<<night<<scale;
    }
    void allRealLabelEntriesUseSharedMenus(){
        QFETCH(bool,night);QFETCH(int,scale);Theme::setDark(night);Theme::setScalePercent(scale);
        TemplateWindow host;host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        for(int page:{int(SideNavigation::ComponentLibrary),int(SideNavigation::AboutPage)}){
            host.showPage(page);QCoreApplication::processEvents();
            auto *label=page==SideNavigation::AboutPage?host.findChild<SelectableLabel *>("updateVersion"):
                host.findChild<SelectableLabel *>();QVERIFY(label);QVERIFY(!label->text().isEmpty());
            for(auto reason:{QContextMenuEvent::Mouse,QContextMenuEvent::Keyboard}){
                label->setSelection(0,0);auto *menu=open(label,reason);QVERIFY(menu);
                QCOMPARE(menu->objectName(),QStringLiteral("selectableTextMenu"));
                auto *copy=menu->findChild<QAction *>("textCopy"),*all=menu->findChild<QAction *>("textSelectAll");
                QVERIFY(copy);QVERIFY(all);QVERIFY(!copy->isEnabled());QVERIFY(all->isEnabled());
                QSignalSpy selected(all,&QAction::triggered);
                clickAction(menu,all);
                QTRY_COMPARE_WITH_TIMEOUT(selected.count(),1,2000);
                QTRY_COMPARE(label->selectedText(),label->text());
                QPointer<AppMenu> retired=menu;QTRY_VERIFY(retired.isNull());
                menu=open(label,reason);QVERIFY(menu);copy=menu->findChild<QAction *>("textCopy");QVERIFY(copy->isEnabled());
                if(scale==100&&page==SideNavigation::ComponentLibrary&&reason==QContextMenuEvent::Mouse)
                    QVERIFY(menu->grab().save(QDir(QCoreApplication::applicationDirPath()).filePath(QString("selectable-text-menu-%1.png").arg(night?"night":"day"))));
                auto *clipboard=QApplication::clipboard();auto *original=new QMimeData;
                if(const auto *data=clipboard->mimeData())for(const auto &format:data->formats())original->setData(format,data->data(format));
                const auto expected=label->selectedText();
                const auto restore=qScopeGuard([&]{if(clipboard->text()==expected)clipboard->setMimeData(original);else delete original;});
                clickAction(menu,copy);
                QCOMPARE(clipboard->text(),expected);retired=menu;QTRY_VERIFY(retired.isNull());
            }
            auto *menu=open(label,QContextMenuEvent::Mouse);QVERIFY(menu);QPointer<AppMenu> retired=menu;
            host.showPage(SideNavigation::FilesPage);QTRY_VERIFY(retired.isNull());
        }
        AppToast::show(&host,"\u63d0\u793a\u6587\u672c\u9009\u62e9");auto *label=host.findChild<SelectableLabel *>("sharedToastText");QVERIFY(label);
        auto *menu=open(label,QContextMenuEvent::Mouse);QVERIFY(menu);
        QPointer<AppMenu> retired=menu;menu->close();QTRY_VERIFY(retired.isNull());
    }
    void toastSelectionAndMenuKeepExpiryPaused(){
        QWidget host;host.resize(500,300);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        AppToast::show(&host,"\u9009\u62e9\u671f\u95f4\u4fdd\u7559\u63d0\u793a");QPointer<SelectableLabel> label=host.findChild<SelectableLabel *>("sharedToastText");QVERIFY(label);
        auto *menu=open(label,QContextMenuEvent::Mouse);QVERIFY(menu);
        QTest::qWait(Theme::toastDurationMs+100);QVERIFY(host.findChild<QWidget *>("sharedToastSurface"));
        auto *all=menu->findChild<QAction *>("textSelectAll");QVERIFY(all);
        QSignalSpy selected(all,&QAction::triggered);
        clickAction(menu,all);
        QTRY_COMPARE_WITH_TIMEOUT(selected.count(),1,2000);
        QTRY_VERIFY(label&&label->selectedText()==label->text());
        QTest::qWait(Theme::toastDurationMs+100);QVERIFY(host.findChild<QWidget *>("sharedToastSurface"));
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(SelectableTextTest)
#include "selectable_text_test.moc"
