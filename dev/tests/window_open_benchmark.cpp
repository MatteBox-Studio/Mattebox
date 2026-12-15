#include <QApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimer>
#include <QWindow>
#include <QScrollArea>
#include <QFile>
#include <QtTest>
#include "runtime/runtime_paths.h"
#include "runtime/process_stats_backend.h"
#include "ui/windows/child_window_host.h"
#include "ui/pages/layout_settings_page.h"
#include "ui/controls/scroll_style.h"
#include "helpers/widget_test_entry.h"
#include "ui/theme/theme.h"
#include "windowing/frameless_window.h"
#include "windowing/title_bar.h"

class OpeningProbe final : public QObject {
public:
    QElapsedTimer clock;
    QWidget *content=nullptr;
    QWindow *target=nullptr;
    qint64 contentPaint=-1,expose=-1;
    bool eventFilter(QObject *object,QEvent *event) override{
        if(object==content&&event->type()==QEvent::Paint&&contentPaint<0)contentPaint=clock.nsecsElapsed();
        if(object==target&&event->type()==QEvent::Expose&&expose<0)
            if(auto *window=qobject_cast<QWindow *>(object);window&&window->isExposed())expose=clock.nsecsElapsed();
        return false;
    }
};

int main(int argc,char **argv){
    qputenv("FRAME_DIAG_SKIP_MEMORY_RELEASE","1");
    QApplication app(argc,argv);app.setQuitOnLastWindowClosed(false);
    QTemporaryDir root;if(!root.isValid()||!RuntimePaths::initialize(root.path(),false))return 1;
    WidgetTestEnvironment::install(app);app.setFont(Theme::font());app.setPalette(Theme::palette());
    QWidget owner;owner.resize(300,200);owner.show();if(!QTest::qWaitForWindowExposed(&owner))return 4;
    auto *host=ChildWindowHost::forOwner(&owner);QJsonArray rows;
    for(int round=0;round<6;++round)for(bool custom:{false,true}){
        if(custom){qunsetenv("FRAMELESS_FORCE_SYSTEM_CHROME");qputenv("FRAMELESS_FORCE_CUSTOM_CHROME","1");}
        else{qunsetenv("FRAMELESS_FORCE_CUSTOM_CHROME");qputenv("FRAMELESS_FORCE_SYSTEM_CHROME","1");}
        QSize preferred;
        {FramelessWindow metrics;const int inset=metrics.shadowInset();
            preferred=QSize(640+2*inset,480+2*inset+(metrics.titleBar()->isHidden()?0:metrics.titleBar()->height()));}
        OpeningProbe probe;app.installEventFilter(&probe);probe.clock.start();qint64 factoryNs=0;
        auto *window=host->open(QString("benchmark-%1-%2").arg(round).arg(custom),"Settings",[&]{
            const qint64 start=probe.clock.nsecsElapsed();probe.content=new LayoutSettingsPage;
            factoryNs=probe.clock.nsecsElapsed()-start;return probe.content;
        },preferred);
        const qint64 returned=probe.clock.nsecsElapsed();
        probe.target=window->windowHandle();
        QEventLoop wait;QTimer watchdog;watchdog.setSingleShot(true);qint64 submitted=-1;
        QObject::connect(window,&FramelessWindow::resourceSettlementReady,&wait,[&]{submitted=probe.clock.nsecsElapsed();wait.quit();});
        QObject::connect(&watchdog,&QTimer::timeout,&wait,&QEventLoop::quit);
        window->requestResourceSettlement();watchdog.start(3000);wait.exec();
        if(submitted<0||probe.contentPaint<0){
            const QJsonObject failure{{"custom",custom},{"submitted",submitted},{"contentPaint",probe.contentPaint},
                {"expose",probe.expose},{"visible",window->isVisible()},{"exposed",window->windowHandle()->isExposed()},
                {"contentVisible",probe.content->isVisible()},{"contentWidth",probe.content->width()},{"contentHeight",probe.content->height()}};
            QFile file(app.arguments().value(1));if(file.open(QIODevice::WriteOnly))file.write(QJsonDocument(failure).toJson());return 2;
        }
        auto *scroll=window->findChild<QScrollArea *>();
        if(scroll->viewport()->size()!=QSize(640,480))return 5;
        ProcessStatsBackend stats;const auto memory=stats.sample(false,true,false).value("memoryDetails").toMap();
        rows.append(QJsonObject{{"round",round},{"custom",custom},{"factoryNs",factoryNs},
            {"openReturnedNs",returned},{"contentPaintNs",probe.contentPaint},{"exposeEventNs",probe.expose},
            {"frameSubmittedNs",submitted},{"objects",window->findChildren<QObject *>().size()},
            {"viewportWidth",scroll->viewport()->width()},{"viewportHeight",scroll->viewport()->height()},
            {"memory",QJsonObject::fromVariantMap(memory)}});
        app.removeEventFilter(&probe);window->close();QCoreApplication::sendPostedEvents(nullptr,QEvent::DeferredDelete);
    }
    QJsonObject result{{"scope","warm process; application events and raster submission, not compositor presentation; hidden shell metrics calibrated before timing"},
        {"platform",QGuiApplication::platformName()},{"qt",qVersion()},{"rows",rows}};
    const QByteArray output=QJsonDocument(result).toJson();
    if(app.arguments().size()>1){QFile file(app.arguments().at(1));if(!file.open(QIODevice::WriteOnly)||file.write(output)!=output.size())return 3;}
    else qInfo().noquote()<<output;
    return 0;
}
