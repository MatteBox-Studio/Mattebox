#include <QtTest>
#include "ui/controls/elided_label.h"
#include "imported/runtime_smoke_input.h"
#include <limits>
#include <QAction>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QLabel>
#include <QPointer>
#include <QTemporaryDir>
#include <QThread>
#include <QWheelEvent>
#include <QElapsedTimer>
#include <QVBoxLayout>
#include <QListView>
#include <QMenu>
#include <QSpinBox>
#include <QScrollBar>
#include <QScopeGuard>
#include "runtime/update/native_io.h"
#include "runtime/runtime_paths.h"
#include "runtime/update/update_controller.h"
#include "runtime/update/update_presentation.h"
#include "helpers/update_network_fixture.h"
#include "ui/controls/action_button.h"
#include "ui/controls/app_dialog.h"
#include "ui/controls/app_menu.h"
#include "ui/controls/text_input.h"
#include "ui/controls/update_card.h"
#include "ui/controls/task_progress.h"
#include "ui/controls/markdown_view.h"
#include "ui/controls/release_notes_view.h"
#include "ui/pages/about_page.h"
#include "ui/theme/theme.h"
#include "ui/windows/child_window_host.h"
#include "ui/windows/template_window.h"
#include "windowing/frameless_window.h"
#include "generated_application_info.h"

using namespace UpdateProtocol;
class UpdateUiTest final : public QObject {
    Q_OBJECT
    QTemporaryDir m_root;
    UpdateOptions options() {
        QFile fixture(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE));
        if (!fixture.open(QIODevice::ReadOnly)) return {};
        const auto value = QJsonDocument::fromJson(fixture.readAll()).object();
        UpdateOptions result; result.enabled = true;
        result.installed = {"0.2-release", QString(64, 'a'), "win-x64"};
        result.publicKeyDer = QByteArray::fromBase64(value.value("publicKeyDer").toString().toLatin1());
        result.cacheDirectory = m_root.filePath("cache");
        return result;
    }
private slots:
    void titleOfflineActionsRemainAvailableDuringAutomaticCheck(){
        QTemporaryDir data;const auto previous=RuntimePaths::applicationRoot();const auto restore=qScopeGuard([&]{RuntimePaths::initialize(previous,false);});QVERIFY(RuntimePaths::initialize(data.path(),false));
        auto script=std::make_shared<UpdateFixture::Script>();UpdateFixture::Response response{200,QByteArray("invalid")};response.readyDelayMs=1500;script->responses.append(response);
        auto config=options();config.manifestUrl=QUrl("https://updates.invalid/manifest");config.route=[](const QUrl &){return QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",8119);};
        config.networkFactory=[script]{return new UpdateFixture::Network(script);};UpdateController controller(config);QVERIFY(controller.check(false));
        TemplateWindow window(nullptr,nullptr,&controller);auto *exporter=window.findChild<QAction *>("exportOfflinePackage"),*importer=window.findChild<QAction *>("importOfflinePackage");
        QVERIFY(exporter&&importer);QVERIFY(exporter->isEnabled());QVERIFY(importer->isEnabled());
        QVERIFY(controller.check(true));QVERIFY(!exporter->isEnabled());QVERIFY(!importer->isEnabled());controller.cancel();QTRY_VERIFY_WITH_TIMEOUT(!controller.snapshot().busy,15000);
    }
    void versionLabelDoesNotRepeatItsVisibleTextAsATip(){
        UpdateController controller(options());UpdateCard card(nullptr,&controller);
        auto *label=card.findChild<QLabel *>("updateVersion");QVERIFY(label);
        QVERIFY(label->toolTip().isEmpty());QVERIFY(!label->text().isEmpty());
    }
    void pendingHistoryMenuCannotAppearAfterCancellationOrHostHide(){
        for(bool hideHost:{false,true}){
            QTemporaryDir root,cache;auto config=options();config.installRoot=root.path();config.cacheDirectory=cache.path();
            auto script=std::make_shared<UpdateFixture::Script>();
            QFile fixture(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE));QVERIFY(fixture.open(QIODevice::ReadOnly));
            UpdateFixture::Response response{200,QJsonDocument(QJsonDocument::fromJson(fixture.readAll()).object().value("envelope").toObject()).toJson()};
            response.readyDelayMs=150;script->responses.append(response);
            config.manifestUrl=QUrl("https://updates.invalid/manifest");
            config.route=[](const QUrl &){return QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",8119);};
            config.networkFactory=[script]{return new UpdateFixture::Network(script);};
            UpdateController controller(config);QWidget host;host.resize(900,500);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
            QVERIFY(controller.check(true));QVERIFY(controller.snapshot().busy);
            auto *layout=new QVBoxLayout(&host);auto *card=new UpdateCard(&host,&controller);layout->addWidget(card);
            auto *action=card->findChild<QAction *>("applicationVersionHistory");QVERIFY(action);action->trigger();
            QPointer<QMenu> menu=card->findChild<QMenu *>("applicationVersionHistoryMenu");QVERIFY(menu);QVERIFY(!menu->isVisible());
            if(hideHost)host.hide();else action->trigger();
            QTRY_VERIFY(menu.isNull());QTRY_VERIFY(!controller.snapshot().busy);
            QTRY_VERIFY(!controller.historySnapshot().busy);
            QVERIFY(!card->findChild<QMenu *>("applicationVersionHistoryMenu"));
        }
    }
    void candidateFallbackUsesExistingCardStatusWithoutAnExtraNotice(){
        for(const auto &header:{QByteArray("invalid-code"),QByteArray("no-active-candidate")})
          for(bool manual:{false,true}){
            QTemporaryDir cache;auto script=std::make_shared<UpdateFixture::Script>();
            QFile fixture(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE));QVERIFY(fixture.open(QIODevice::ReadOnly));
            const auto envelope=QJsonDocument(QJsonDocument::fromJson(fixture.readAll()).object().value("envelope").toObject()).toJson();
            UpdateFixture::Response response{200,envelope};response.headers.append(QPair<QByteArray,QByteArray>{"X-Candidate-Access",header});
            script->responses.append(response);auto config=options();config.cacheDirectory=cache.path();
            config.manifestUrl=QUrl("https://updates.invalid/manifest");config.internalCode="123456";
            config.route=[](const QUrl &){return QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",8119);};
            config.networkFactory=[script]{return new UpdateFixture::Network(script);};
            UpdateController controller(config);UpdateCard card(nullptr,&controller);
            QSignalSpy rejected(&controller,&UpdateController::operationRejected);
            QSignalSpy maintenance(&controller,&UpdateController::maintenanceNoticeRequested);
            QVERIFY(controller.check(manual));QTRY_VERIFY(!controller.snapshot().busy);
            auto *status=card.findChild<QLabel *>("updateStatus");QVERIFY(status);
            const auto presentation=presentUpdate(controller.snapshot());
            QCOMPARE(status->text(),presentation.statusText);
            auto ordinary=controller.snapshot();ordinary.candidateAccess=CandidateAccess::Unknown;
            QCOMPARE(status->text(),presentUpdate(ordinary).statusText);
            QCOMPARE(presentation.command,UpdatePresentation::Command::Download);
            QVERIFY(card.findChild<QAction *>("applicationUpdateAction")->isEnabled());
            QCOMPARE(rejected.count(),0);QCOMPARE(maintenance.count(),0);
          }
    }
    void bundledHistoryContainsConfiguredVersionAndAuthoredHistory(){
        AboutPage page;
        auto *view=dynamic_cast<ReleaseNotesView *>(page.findChild<QWidget *>("aboutChangelog"));QVERIFY(view);
        const auto text=view->toPlainText();const auto expected="v"+QString::fromLatin1(ApplicationInfo::version);
        QVERIFY2(text.contains(expected),qPrintable(text));
        QFile authored(RuntimePaths::configFile("ChangeLog.md"));QVERIFY(authored.open(QIODevice::ReadOnly));
        const auto markdown=QString::fromUtf8(authored.readAll());
        QStringList versions;
        for(const auto &line:markdown.split('\n'))if(line.startsWith("## v"))versions.append(line.mid(3).section(' ',0,0));
        QVERIFY(!versions.isEmpty());QCOMPARE(versions.first(),expected);
        QCOMPARE(view->sectionCount(),versions.size());
        int position=-1;
        for(const auto &version:versions){const auto next=text.indexOf(version,position+1);QVERIFY2(next>position,qPrintable(version));position=next;}
    }
    void previewUsesOnlyLatestReleaseWhileAboutKeepsHistory(){
        const QString text="# History\n\n## v0.2 (2026-10-19)\nLatest body\n\n## v0.1 (2026-10-18)\nOld body\n";
        ReleaseNotesView history;history.setMarkdownText(text);QCOMPARE(history.sectionCount(),2);
        ReleaseNotesView preview(nullptr,ReleaseNotesView::Scope::LatestVersion);preview.setMarkdownText(text);
        QCOMPARE(preview.sectionCount(),1);QVERIFY(preview.sectionExpanded(0));
        QVERIFY(preview.toPlainText().contains("Latest body"));QVERIFY(!preview.toPlainText().contains("v0.1"));
        preview.setMarkdownText("Plain release notes");QCOMPARE(preview.sectionCount(),0);
        QVERIFY(preview.toPlainText().contains("Plain release notes"));
    }
    void historyMenuUsesRealInventoryAndOneRecycledEditor_data(){
        QTest::addColumn<bool>("night");QTest::addColumn<int>("scale");
        for(int scale:{85,100,125,150,175,200})for(bool night:{false,true})
            QTest::newRow(qPrintable(QString::number(scale)+(night?"-night":"-day")))<<night<<scale;
    }
    void historyMenuUsesRealInventoryAndOneRecycledEditor(){
        QFETCH(bool,night);QFETCH(int,scale);Theme::setScalePercent(scale);Theme::setDark(night);
        QFile fixture(QString::fromUtf8(FRAME_HISTORY_FIXTURE));QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto value=QJsonDocument::fromJson(fixture.readAll()).object();
#ifdef Q_OS_WIN
        const QString profile="win-x64";
#else
        const QString profile="linux-x64";
#endif
        const auto rows=value["profiles"].toObject()[profile].toArray();
        QTemporaryDir temporary,cache;const auto root=std::filesystem::u8path(temporary.path().toUtf8().constData());
        const auto decoded=[](const QJsonValue &data){return QByteArray::fromBase64(data.toString().toLatin1());};
        const auto seed=[&](int index){
            const auto row=rows[index].toObject();std::string error;
            if(!NativeUpdate::removeOwnedTree(root/"runtime",&error))return false;
            const auto files=row["files"].toObject();
            const auto write=[&](const std::filesystem::path &file,const QByteArray &body){
                return NativeUpdate::makeDirectory(file.parent_path(),&error)
                    &&NativeUpdate::durableWrite(file,{body.constData(),std::size_t(body.size())},&error);
            };
            for(auto it=files.begin();it!=files.end();++it)if(!write(root/std::filesystem::u8path(it.key().toUtf8().constData()),decoded(it.value())))return false;
            return write(root/"runtime/update.manifest",decoded(row["manifest"]))&&write(root/"runtime/update.signature",decoded(row["signature"]));
        };
        const auto key=decoded(value["publicKeyDer"]);
        NativeUpdate::InstallIdentity identity{"CRoundedFrame",profile.toStdString(),{key.begin(),key.end()}};
        NativeUpdate::VersionHistory history(root,identity);std::string error;
        QVERIFY(seed(0));QVERIFY(history.markPublic(rows[0].toObject()["releaseId"].toString().toStdString(),&error));
        QVERIFY(history.save(&error));QVERIFY(seed(1));
        UpdateOptions config;config.enabled=true;config.installRoot=temporary.path();config.cacheDirectory=cache.path();
        config.publicKeyDer=key;config.installed={"0.3-release",{},profile};
        UpdateController controller(config);QSignalSpy restart(&controller,&UpdateController::restartAuthorized);
        QWidget host;auto *layout=new QVBoxLayout(&host);auto *card=new UpdateCard(&host,&controller);
        layout->addWidget(card);layout->addStretch();host.resize(1000,600);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *action=card->findChild<QAction *>("applicationVersionHistory");QVERIFY(action);
        QElapsedTimer coldOpen;coldOpen.start();action->trigger();
        const auto elapsed=coldOpen.elapsed();qInfo("history-menu cold-open-ms=%lld",static_cast<long long>(elapsed));
        QVERIFY2(elapsed<500,"Opening history blocked the UI thread for at least half a second");
        QPointer<QMenu> menu=card->findChild<QMenu *>("applicationVersionHistoryMenu");QVERIFY(menu);
        QVERIFY2(menu->findChild<QLabel *>("historyStatus")->isHidden(),"Cold inventory feedback must not insert a transient loading text row");
        QTRY_VERIFY(menu->isVisible());
        QVERIFY(controller.historySnapshot().loaded||!controller.historySnapshot().error.isEmpty());
        const auto coldGeometry=menu->geometry();QTRY_VERIFY(!controller.historySnapshot().busy);
        QCOMPARE(menu->geometry(),coldGeometry);
        QCOMPARE(controller.historySnapshot().versions.size(),std::size_t(1));
        auto *view=menu->findChild<QListView *>("versionHistoryList");QVERIFY(view);QCOMPARE(view->model()->rowCount(),1);
        auto *start=menu->findChild<QAbstractButton *>("startHistorySwitch");QVERIFY(start);QVERIFY(!start->isEnabled());
        const auto index=view->model()->index(0,0);
        RuntimeSmokeInput input(false);input.activate(menu->windowHandle());
        input.mouse(menu->windowHandle(),QEvent::MouseMove,QPointF(1,1));
        input.mouse(menu->windowHandle(),QEvent::MouseMove,view->viewport()->mapTo(menu,view->visualRect(index).center()));
        QVERIFY(menu->findChild<QWidget *>("historySelectionMark"));
        {
            auto *mark=menu->findChild<QWidget *>("historySelectionMark");const auto image=mark->grab().toImage();int outline=0;
            const auto distance=[](QColor a,QColor b){return qMax(qAbs(a.red()-b.red()),qMax(qAbs(a.green()-b.green()),qAbs(a.blue()-b.blue())));};
            for(int y=0;y<image.height();++y)for(int x=0;x<image.width();++x)
                if(distance(image.pixelColor(x,y),Theme::text)<distance(Theme::hover,Theme::text)/2)++outline;
            QVERIFY(QDir().mkpath(QStringLiteral(FRAME_UPDATE_UI_OUTPUT)));
            QVERIFY(image.save(QStringLiteral(FRAME_UPDATE_UI_OUTPUT)+QString("/history-slot-%1-%2.png").arg(night?"night":"day").arg(scale)));
            QVERIFY2(outline>Theme::menuCheckDiameter(),"Hovered unselected history row needs an empty circular selection slot");
        }
        QTest::mouseClick(view->viewport(),Qt::LeftButton,Qt::NoModifier,view->visualRect(index).center());
        QTRY_VERIFY(start->isEnabled());QCOMPARE(restart.count(),0);
        const auto selectedMarkHasInk=[&]{
            auto *mark=menu->findChild<QWidget *>("historySelectionMark");
            if(!mark)return false;
            const auto pixels=mark->grab().toImage();int blue=0;
            for(int y=0;y<pixels.height();++y)for(int x=0;x<pixels.width();++x)
                if(pixels.pixelColor(x,y)==QColor("#0078d4"))++blue;
            return blue>Theme::menuCheckDiameter()*Theme::menuCheckDiameter()/5;
        };
        QVERIFY2(selectedMarkHasInk(),"Selection changed after hover without updating its shared circular mark");
        auto *pin=menu->findChild<QAbstractButton *>("pinHistoryVersion");QVERIFY(pin);
        QPointer<QWidget> stableEditor=menu->findChild<QWidget *>("versionHistoryRowEditor");
        const auto stableMenuSize=menu->size();const auto stableViewRect=view->geometry();
        QSignalSpy modelResets(view->model(),&QAbstractItemModel::modelReset);
        QSignalSpy currentChanges(view->selectionModel(),&QItemSelectionModel::currentChanged);
        QSignalSpy scrollChanges(view->verticalScrollBar(),&QScrollBar::valueChanged);
        QSignalSpy updateChanges(&controller,&UpdateController::changed);
        auto *unrelatedDelete=menu->findChild<QAbstractButton *>("deleteHistoryVersion");QVERIFY(unrelatedDelete);
        const auto stableDeletePixels=unrelatedDelete->grab().toImage(),stableStartPixels=start->grab().toImage();
        QTest::mouseClick(pin,Qt::LeftButton);
        QCOMPARE(unrelatedDelete->grab().toImage(),stableDeletePixels);
        QCOMPARE(start->grab().toImage(),stableStartPixels);
        QVERIFY(!controller.snapshot().busy);
        auto *updateButton=dynamic_cast<ActionButton *>(card->findChild<QAbstractButton *>("applicationUpdateActionButton"));QVERIFY(updateButton);QVERIFY(!updateButton->activityRunning());
        QVERIFY2(menu->findChild<QLabel *>("historyStatus")->isHidden(),"A cached inventory must not gain a temporary loading row during a pin mutation");
        QCOMPARE(menu->size(),stableMenuSize);QCOMPARE(view->geometry(),stableViewRect);
        QTRY_VERIFY(!controller.historySnapshot().busy);
        QCOMPARE(updateChanges.count(),0);QVERIFY(!updateButton->activityRunning());
        QCOMPARE(modelResets.count(),0);QCOMPARE(currentChanges.count(),0);QCOMPARE(scrollChanges.count(),0);QVERIFY(stableEditor);
        QTRY_VERIFY(controller.historySnapshot().versions[0].pinned);QVERIFY(menu->isVisible());
        QVERIFY(controller.historySnapshot().loaded);
        if(scale==100)for(bool pinned:{false,true}){
            QTRY_VERIFY(!controller.snapshot().busy);QTRY_VERIFY(pin->isEnabled());
            QTest::mouseClick(pin,Qt::LeftButton);QTRY_VERIFY(!controller.historySnapshot().busy);
            QTRY_COMPARE(controller.historySnapshot().versions[0].pinned,pinned);
            QVERIFY(stableEditor);QCOMPARE(modelResets.count(),0);QCOMPARE(menu->size(),stableMenuSize);
            QCOMPARE(pin->property("historyPinned").toBool(),pinned);
        }
        QCOMPARE(menu->findChildren<QWidget *>("versionHistoryRowEditor").size(),1);
        auto *limit=menu->findChild<QSpinBox *>("historyRetention");QVERIFY(limit);QCOMPARE(limit->minimum(),1);QCOMPARE(limit->maximum(),10);
        auto *editor=limit->findChild<QLineEdit *>();QVERIFY(editor);QVERIFY(!editor->hasFrame());
        QCOMPARE(editor->contextMenuPolicy(),Qt::DefaultContextMenu);
        QCOMPARE(editor->palette().color(QPalette::Text),Theme::text);
        auto *footerLabel=menu->findChild<QLabel *>("historyRetentionLabel");QVERIFY(footerLabel);
        auto *unit=menu->findChild<QLabel *>("historyRetentionUnit");QVERIFY(unit);
        QCOMPARE(unit->font().pixelSize(),footerLabel->font().pixelSize());
        auto *selection=menu->findChild<QWidget *>("historySelectionMark");QVERIFY(selection);
        auto *remove=menu->findChild<QAbstractButton *>("deleteHistoryVersion");QVERIFY(remove);
        QCOMPARE(footerLabel->mapTo(menu,QPoint()).x(),view->viewport()->mapTo(menu,QPoint()).x());
        QCOMPARE(start->mapTo(menu,QPoint(start->width(),0)).x(),view->viewport()->mapTo(menu,QPoint(view->viewport()->width(),0)).x());
        auto *versionLabel=menu->findChild<QLabel *>("historyVersionLabel");QVERIFY(versionLabel);
        qInfo()<<"history-name-metrics"<<scale<<view->size()<<view->viewport()->size()<<view->sizeHintForColumn(0)
            <<view->verticalScrollBar()->isVisible()<<versionLabel->size()<<versionLabel->font()
            <<versionLabel->fontMetrics().horizontalAdvance(index.data().toString());
        QCOMPARE(versionLabel->text(),index.data().toString());
        auto *savedAt=menu->findChild<QLabel *>("historySavedAt");QVERIFY(savedAt);
        QVERIFY(view->sizeHintForRow(0)<=qMax(Theme::actionHeight(),QFontMetrics(Theme::font(Theme::bodyFontPixels())).height()+2*Theme::menuItemVerticalPadding()));
        const int formInset=AppMenu::formContentInset();QCOMPARE(view->parentWidget()->layout()->contentsMargins(),QMargins(formInset,formInset,formInset,formInset));
        QVERIFY(savedAt->width()>=savedAt->fontMetrics().horizontalAdvance(savedAt->text()));
        QVERIFY(versionLabel->mapTo(menu,QPoint()).x()-selection->mapTo(menu,QPoint(selection->width(),0)).x()>=Theme::menuCheckTextPadding());
        if(scale==100){
            const auto initial=menu->size();
            for(int liveScale:{200,85,175,100}){
                Theme::setScalePercent(liveScale);
                QTRY_VERIFY(menu->isVisible());
                QTRY_COMPARE(unit->font().pixelSize(),Theme::dp(Theme::settingsFontPixels()));
                QTRY_VERIFY(savedAt->width()>=savedAt->fontMetrics().horizontalAdvance(savedAt->text()));
                QTRY_COMPARE(versionLabel->text(),index.data().toString());
                QTRY_COMPARE(footerLabel->mapTo(menu,QPoint()).x(),view->viewport()->mapTo(menu,QPoint()).x());
                QTRY_COMPARE(start->mapTo(menu,QPoint(start->width(),0)).x(),view->viewport()->mapTo(menu,QPoint(view->viewport()->width(),0)).x());
                for(auto *control:menu->findChildren<QWidget *>()){
                    if(!control->isVisible()||(!qobject_cast<QAbstractButton *>(control)&&control!=limit))continue;
                    QTRY_VERIFY(control->parentWidget()->rect().contains(control->geometry()));
                    QTRY_VERIFY(menu->rect().contains(QRect(control->mapTo(menu,QPoint()),control->size())));
                }
                QTRY_VERIFY(menu->screen()->availableGeometry().contains(menu->geometry()));
            }
            QTRY_COMPARE(menu->size(),initial);
            const auto local=unit->rect().center();
            QWheelEvent wheel(local,unit->mapToGlobal(local),QPoint(),QPoint(0,120),Qt::NoButton,
                              Qt::ControlModifier,Qt::NoScrollPhase,false);
            QApplication::sendEvent(unit,&wheel);QVERIFY(wheel.isAccepted());QCOMPARE(Theme::scalePercent(),107);
            QTRY_VERIFY(menu->rect().contains(QRect(limit->mapTo(menu,QPoint()),limit->size())));
            Theme::setScalePercent(100);QTRY_COMPARE(menu->size(),initial);
        }
        for(auto *control:menu->findChildren<QWidget *>()){
            if(!control->isVisible()||(!qobject_cast<QAbstractButton *>(control)&&control!=limit))continue;
            const QRect bounds(control->mapTo(menu,QPoint()),control->size());
            QVERIFY2(menu->rect().contains(bounds),qPrintable(control->objectName()+" outside menu: "+
                QString::number(bounds.x())+","+QString::number(bounds.y())+" "+QString::number(bounds.width())+"x"+QString::number(bounds.height())));
            QVERIFY2(control->parentWidget()->rect().contains(control->geometry()),qPrintable(control->objectName()+" outside parent"));
            QVERIFY2(control->width()>=control->sizeHint().width(),qPrintable(control->objectName()+" below intrinsic width"));
        }
        const auto output=QString::fromUtf8(FRAME_UPDATE_UI_OUTPUT);
        const auto rendered=menu->grab();const auto pixels=rendered.toImage();
        const auto colorAt=[&](QPoint point){return pixels.pixelColor(qRound(point.x()*pixels.devicePixelRatio()),qRound(point.y()*pixels.devicePixelRatio()));};
        const auto rowRect=view->visualRect(view->model()->index(0,0));
        QCOMPARE(colorAt(selection->mapTo(menu,QPoint(selection->width()+Theme::dp(2),selection->height()/2))).rgba(),Theme::selection.rgba());
        QVERIFY(colorAt(view->viewport()->mapTo(menu,rowRect.topLeft()+QPoint(2,2)))!=Theme::selection);
        const auto mark=QRect(view->viewport()->mapTo(menu,rowRect.topLeft()+QPoint(Theme::dp(10),0)),QSize(Theme::menuCheckSlot(),rowRect.height()));
        int blue=0;for(int y=mark.top();y<mark.bottom();++y)for(int x=mark.left();x<mark.right();++x)
            if(colorAt(QPoint(x,y))==QColor("#0078d4"))++blue;
        QVERIFY2(blue>Theme::menuCheckDiameter()*Theme::menuCheckDiameter()/5,"Missing shared circular selection indicator");
        QVERIFY(QDir().mkpath(output));QVERIFY(rendered.save(QDir(output).filePath(
            QString("history-%1-%2.png").arg(night?"night":"day").arg(scale))));
        QTest::mouseClick(start,Qt::LeftButton);QTRY_VERIFY(menu.isNull());QCOMPARE(restart.count(),0);
        auto *dialog=host.findChild<AppDialog *>();QVERIFY(dialog);QVERIFY(dialog->isVisible());
        dialog->close();QTRY_VERIFY(host.findChild<AppDialog *>()==nullptr);
        QCOMPARE(restart.count(),0);
        QVERIFY(QFileInfo::exists(temporary.filePath("runtime/update.manifest")));
        if(scale==100){
            for(int cycle=0;cycle<3;++cycle){
                QTRY_VERIFY(!controller.snapshot().busy);action->trigger();
                QPointer<QMenu> warm=card->findChild<QMenu *>("applicationVersionHistoryMenu");QVERIFY(warm);
                auto *list=warm->findChild<QListView *>("versionHistoryList");QVERIFY(list);QCOMPARE(list->model()->rowCount(),1);
                QVERIFY(warm->findChild<QLabel *>("historyStatus")->isHidden());
                const auto bounds=warm->geometry();QSignalSpy resets(list->model(),&QAbstractItemModel::modelReset);
                QTRY_VERIFY(!controller.historySnapshot().busy);QTRY_VERIFY(!controller.snapshot().busy);
                QCOMPARE(warm->geometry(),bounds);QCOMPARE(resets.count(),0);
                if(cycle==0){
                    {NativeUpdate::InstallLock held(NativeUpdate::updateDirectory(root));QVERIFY(held.acquired());
                      QVERIFY(controller.refreshHistory());QTRY_VERIFY(!controller.historySnapshot().busy);
                      QVERIFY(!controller.historySnapshot().error.isEmpty());QCOMPARE(controller.historySnapshot().versions.size(),std::size_t(1));
                      QVERIFY(warm->findChild<QLabel *>("historyStatus")->isHidden());QCOMPARE(resets.count(),0);}
                    QTRY_VERIFY(!controller.snapshot().busy);QVERIFY(controller.refreshHistory());QTRY_VERIFY(!controller.historySnapshot().busy);
                    QVERIFY(controller.historySnapshot().error.isEmpty());QCOMPARE(warm->geometry(),bounds);
                }
                warm->close();QTRY_VERIFY(warm.isNull());
            }
            QVERIFY(controller.deleteHistoryVersion(QString::fromStdString(controller.historySnapshot().versions[0].id)));
            QTRY_VERIFY(controller.historySnapshot().versions.empty());QTRY_VERIFY(!controller.historySnapshot().busy);
            action->trigger();QPointer<QMenu> empty=card->findChild<QMenu *>("applicationVersionHistoryMenu");QVERIFY(empty);
            QTRY_VERIFY(empty->isVisible());const auto initial=empty->size();
            for(int liveScale:{200,85,175,100}){
                Theme::setScalePercent(liveScale);
                auto *field=empty->findChild<QSpinBox *>("historyRetention");QVERIFY(field);
                QTRY_VERIFY(field->parentWidget()->rect().contains(field->geometry()));
                QTRY_VERIFY(empty->screen()->availableGeometry().contains(empty->geometry()));
                QTRY_COMPARE(empty->findChild<QLabel *>("historyRetentionUnit")->font().pixelSize(),Theme::dp(Theme::settingsFontPixels()));
                auto *status=empty->findChild<QLabel *>("historyStatus");QVERIFY(status);
                auto *footer=empty->findChild<QLabel *>("historyRetentionLabel");QVERIFY(footer);
                QCOMPARE(status->mapTo(empty,QPoint()).x(),footer->mapTo(empty,QPoint()).x());
                QTRY_VERIFY(footer->mapTo(empty,QPoint()).y()-status->mapTo(empty,QPoint(0,status->height())).y()>=Theme::dp(3*Theme::controlSpacing));
            }
            QTRY_COMPARE(empty->size(),initial);
            QVERIFY(empty->grab().save(QDir(output).filePath(night?"history-empty-night.png":"history-empty-day.png")));
            QTRY_VERIFY(!controller.historySnapshot().busy);
            QVERIFY(controller.setHistoryRetention(0));QTRY_VERIFY(!controller.historySnapshot().busy);
            QTRY_VERIFY(!controller.historySnapshot().error.isEmpty());
            auto *status=empty->findChild<QLabel *>("historyStatus");auto *footer=empty->findChild<QLabel *>("historyRetentionLabel");
            QTRY_VERIFY(footer->mapTo(empty,QPoint()).y()-status->mapTo(empty,QPoint(0,status->height())).y()>=Theme::dp(3*Theme::controlSpacing));
            empty->close();QTRY_VERIFY(empty.isNull());
        }
    }
    void passwordDialogPreservesSpacesAndRetriesWithoutClosing(){
        QWidget host;host.resize(700,500);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        QStringList submitted;int cancelled=0;
        auto *dialog=AppDialog::password(&host,"Password","Enter the archive password",[&](QString value){submitted<<value;},[&]{++cancelled;});
        QCOMPARE(dialog->editor()->echoMode(),QLineEdit::Password);
        dialog->editor()->setText(" leading \\\"quote\\\" ");dialog->accept();
        QCOMPARE(submitted,QStringList{" leading \\\"quote\\\" "});QVERIFY(dialog->isVisible());
        QVERIFY(dialog->editor()->text().isEmpty());QVERIFY(!dialog->editor()->isEnabled());
        dialog->accept();QCOMPARE(submitted.size(),1);
        dialog->setPending(false);dialog->setMessage("Incorrect password; try again");
        dialog->editor()->setText("  ");dialog->accept();QCOMPARE(submitted.last(),QString("  "));
        QCOMPARE(cancelled,0);dialog->close();QCOMPARE(cancelled,1);
    }
    void failedImportThenRestartOffersAndDownloadsTheNewOnlinePackage_data(){
        QTest::addColumn<bool>("portable");QTest::newRow("portable")<<true;QTest::newRow("signed-envelope")<<false;
    }
    void failedImportThenRestartOffersAndDownloadsTheNewOnlinePackage(){
        QFETCH(bool,portable);QTemporaryDir root,cache;
        QFile vectors(QDir(QFileInfo(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)).absolutePath()).filePath("update_restart.json"));
        QVERIFY(vectors.open(QIODevice::ReadOnly));const auto data=QJsonDocument::fromJson(vectors.readAll()).object();
        const auto local=data.value("local").toObject(),latest=data.value("latest").toObject();
        const auto signedBytes=[](const QJsonObject &value){return QJsonDocument(value.value("envelope").toObject()).toJson();};
        auto script=std::make_shared<UpdateFixture::Script>();auto config=options();
        config.installRoot=root.path();config.cacheDirectory=cache.path();config.manifestUrl=QUrl("https://updates.invalid/manifest");
        config.publicKeyDer=QByteArray::fromBase64(data.value("publicKeyDer").toString().toLatin1());
        config.route=[](const QUrl &){return QNetworkProxy(QNetworkProxy::HttpProxy,"127.0.0.1",8119);};
        config.networkFactory=[script]{return new UpdateFixture::Network(script);};
        UpdateController controller(config);QWidget host;auto *layout=new QVBoxLayout(&host);
        auto *card=new UpdateCard(&host,&controller);layout->addWidget(card);host.resize(900,500);host.show();QVERIFY(QTest::qWaitForWindowExposed(&host));
        const auto popup=[&]()->AppDialog *{for(auto *dialog:host.findChildren<AppDialog *>())if(dialog->isVisible())return dialog;return nullptr;};
        script->responses={{200,signedBytes(local)},{200,QByteArray::fromBase64(local.value("body").toString().toLatin1())}};
        QVERIFY(controller.check(false));QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(controller.download());QTRY_VERIFY(!controller.snapshot().busy);QTRY_VERIFY(popup());popup()->close();QTRY_VERIFY(!popup());
        const auto retained=controller.snapshot().verifiedArchive;
        QFile invalid(root.filePath("invalid.7z"));QVERIFY(invalid.open(QIODevice::WriteOnly));invalid.write("invalid");invalid.close();
        QVERIFY(portable?controller.applyPortableOffline(invalid.fileName()):controller.importOffline(invalid.fileName()));QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state,UpdateSnapshot::State::Ready);QCOMPARE(controller.snapshot().verifiedArchive,retained);
        QVERIFY(!controller.snapshot().portableOffline);
        script->responses={{200,signedBytes(latest)}};const auto requests=script->requests.size();
        auto *restart=card->findChild<QAction *>("applicationUpdateAction");QVERIFY(restart);restart->trigger();
        QTRY_VERIFY(!controller.snapshot().busy);QCOMPARE(script->requests.size(),requests+1);
        QVERIFY(controller.snapshot().replacement);QTRY_VERIFY(popup());
        auto *accept=popup()->findChild<QAbstractButton *>("dialogAcceptButton");QVERIFY(accept);
        QCOMPARE(accept->text(),QString::fromUtf16(u"\u4f18\u5148\u4e0b\u8f7d\u6700\u65b0\u7684"));
        script->responses={{200,QByteArray::fromBase64(latest.value("body").toString().toLatin1())}};
        QTest::mouseClick(accept,Qt::LeftButton);QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(!controller.snapshot().replacement);QVERIFY(controller.snapshot().error.isEmpty());
        QVERIFY(controller.snapshot().verifiedArchive!=retained);QVERIFY(QFileInfo::exists(controller.snapshot().verifiedArchive));
        QVERIFY(!QFileInfo::exists(retained));
    }
    void sharedControllerShowsOnlyOneCompletionDialogAcrossWindows() {
        QFile fixture(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE));QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto value=QJsonDocument::fromJson(fixture.readAll()).object();
        QTemporaryDir input,cache;auto config=options();config.cacheDirectory=cache.path();
        QFile manifest(input.filePath("manifest.json")),archive(input.filePath("archive.zip"));
        QVERIFY(manifest.open(QIODevice::WriteOnly));manifest.write(QJsonDocument(value.value("envelope").toObject()).toJson());manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly));archive.write(QByteArray(1024*1024+7,'x'));archive.close();
        UpdateController controller(config);QWidget first,second;
        auto *a=new QVBoxLayout(&first);a->addWidget(new UpdateCard(&first,&controller));
        auto *b=new QVBoxLayout(&second);b->addWidget(new UpdateCard(&second,&controller));
        first.resize(900,400);second.resize(900,400);first.show();second.show();
        QVERIFY(QTest::qWaitForWindowExposed(&first));QVERIFY(QTest::qWaitForWindowExposed(&second));
        QVERIFY(controller.importOffline(manifest.fileName(),archive.fileName()));QTRY_VERIFY(!controller.snapshot().busy);
        int dialogs=0;
        for(auto *host:{&first,&second})for(auto *dialog:host->findChildren<AppDialog *>())if(dialog->isVisible()){
            ++dialogs;
            auto *accept=dialog->findChild<QAbstractButton *>("dialogAcceptButton");
            auto *alternate=dialog->findChild<QAbstractButton *>("dialogAlternateButton");
            QVERIFY(accept);QVERIFY(alternate);
            QTRY_VERIFY(alternate->mapTo(dialog,QPoint()).x()<accept->mapTo(dialog,QPoint()).x());
            QCOMPARE(accept->text(),QString::fromUtf16(u"\u5173\u95ed\u8f6f\u4ef6\u5e76\u66f4\u65b0"));
            QCOMPARE(alternate->text(),QString::fromUtf16(u"\u7b49\u4e00\u4f1a"));
        }
        QCOMPARE(dialogs,1);
    }
    void initTestCase() {
        QVERIFY(m_root.isValid()); QVERIFY(RuntimePaths::initialize(m_root.path(), false));
        qApp->setQuitOnLastWindowClosed(false);
    }
    void cleanup() { Theme::setScalePercent(100); Theme::setDark(false); }
    void disabledSourcePolicyDoesNotCreateJobs() {
        UpdateOptions config; config.installed.currentVersion = "0.2-release";
        UpdateController controller(config);
        UpdateCard card(nullptr, &controller);
        card.show(); QVERIFY(QTest::qWaitForWindowExposed(&card));
        auto *check = card.findChild<QAbstractButton *>("applicationUpdateActionButton");
        QCOMPARE(card.findChildren<QAbstractButton *>().size(), 3);
        QVERIFY(check->isVisible()); QVERIFY(check->isEnabled());
        QCOMPARE(check->text(), QString::fromUtf16(u"\u68c0\u67e5\u66f4\u65b0"));
        QSignalSpy clicked(check, &QAbstractButton::clicked);
        QSignalSpy triggered(card.findChild<QAction *>("applicationUpdateAction"), &QAction::triggered);
        QSignalSpy rejected(&controller, &UpdateController::operationRejected);
        QTest::mouseClick(check, Qt::LeftButton); check->click();
        QCOMPARE(clicked.count(), 2); QCOMPARE(triggered.count(), 2); QCOMPARE(rejected.count(), 2);
        QCOMPARE(check->cursor().shape(), Qt::PointingHandCursor);
        QVERIFY(card.findChild<QWidget *>("sharedToastSurface"));
        QVERIFY(!card.findChild<QAbstractButton *>("previewApplicationUpdateButton")->isVisible());
        QVERIFY(card.findChild<QAbstractButton *>("applicationVersionHistoryButton")->isVisible());
        QVERIFY(card.findChild<QLabel *>("updateStatus")->isVisible());
        QVERIFY(!controller.check());
        QVERIFY(!card.findChild<QLabel *>("updateDetail")->isVisible());
        QVERIFY(!card.findChild<QWidget *>("updateProgress")->isVisible());
        QVERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.findChildren<QThread *>().size(), 0);
    }
    void realAboutPageKeepsCheckEntryWithoutImplementationSubtitle_data() { responsiveLayout_data(); }
    void realAboutPageKeepsCheckEntryWithoutImplementationSubtitle() {
        QFETCH(int, scale); QFETCH(bool, dark);
        Theme::setScalePercent(scale); Theme::setDark(dark);
        AboutPage page; page.resize(900, 600); page.show(); QVERIFY(QTest::qWaitForWindowExposed(&page));
        auto *check = page.findChild<QAbstractButton *>("applicationUpdateActionButton");
        QVERIFY(check); QVERIFY(check->isVisible());
        QCOMPARE(check->text(), QString::fromUtf16(u"\u68c0\u67e5\u66f4\u65b0"));
        for (auto *label : page.findChildren<QLabel *>()) QVERIFY(!label->text().contains("C++ / Qt Widgets"));
        auto *card = page.findChild<UpdateCard *>("applicationUpdateCard");
        auto *notes = page.findChild<QWidget *>("aboutChangelog");
        QVERIFY(card); QVERIFY(notes);
        QCOMPARE(notes->y() - (card->y() + card->height()), Theme::dp(Theme::controlSpacing));
        const auto status = page.findChild<QLabel *>("updateStatus"); QVERIFY(status);
        QCOMPARE(status->palette().color(QPalette::WindowText), Theme::linkTextColor());
        QVERIFY(QDir().mkpath(QStringLiteral(FRAME_UPDATE_UI_OUTPUT)));
        QVERIFY(page.grab().save(QStringLiteral(FRAME_UPDATE_UI_OUTPUT) + "/about-source-" + QString::number(scale) + (dark ? "-night.png" : "-day.png")));
    }
    void responsiveLayout_data() {
        QTest::addColumn<int>("scale"); QTest::addColumn<bool>("dark");
        for (int scale : {100, 150, 200}) for (bool dark : {false, true})
            QTest::newRow(qPrintable(QString::number(scale) + (dark ? "-night" : "-day"))) << scale << dark;
    }
    void responsiveLayout() {
        QFETCH(int, scale); QFETCH(bool, dark);
        Theme::setScalePercent(scale); Theme::setDark(dark);
        UpdateController controller(options());
        QWidget host; auto *layout = new QVBoxLayout(&host);
        auto *card = new UpdateCard(&host, &controller); layout->addWidget(card); layout->addStretch();
        host.resize(640, 640); host.show(); QVERIFY(QTest::qWaitForWindowExposed(&host));
        QCoreApplication::processEvents();
        QVERIFY2(card->width() <= host.width(), "Update card must not force the host wider");
        const auto buttons = card->findChildren<QAbstractButton *>();
        for (auto *button : buttons) {
            if (!button->isVisible()) continue;
            QVERIFY(card->rect().contains(QRect(button->mapTo(card, QPoint()), button->size())));
            QCOMPARE(button->size(), button->sizeHint());
            for (auto *other : buttons) if (other != button && other->isVisible()) {
                const QRect bounds(button->mapTo(card, QPoint()), button->size());
                const QRect otherBounds(other->mapTo(card, QPoint()), other->size());
                QVERIFY(!bounds.intersects(otherBounds));
            }
        }
        const auto image = host.grab().toImage(); QVERIFY(!image.isNull());
        const QString output = QStringLiteral(FRAME_UPDATE_UI_OUTPUT);
        QVERIFY(QDir().mkpath(output));
        QVERIFY(image.save(output + '/' + QString::number(scale) + (dark ? "-night.png" : "-day.png")));
    }
    void stateTextPreviewAndSingleActionAreVerifiedInTheRealCard_data(){
        QTest::addColumn<bool>("night");QTest::newRow("day")<<false;QTest::newRow("night")<<true;
    }
    void stateTextPreviewAndSingleActionAreVerifiedInTheRealCard() {
        QFETCH(bool,night);Theme::setDark(night);
        using State = UpdateSnapshot::State;
        QFile fixture(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)); QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto value = QJsonDocument::fromJson(fixture.readAll()).object();
        const auto envelope = QJsonDocument(value.value("envelope").toObject()).toJson();
        const QByteArray body(1024 * 1024 + 7, 'x');
        auto script = std::make_shared<UpdateFixture::Script>();
        auto config = options(); QTemporaryDir cache; config.cacheDirectory = cache.path();
        config.manifestUrl = QUrl("https://updates.invalid/manifest");
        config.route = [](const QUrl &) { return QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 8119); };
        config.networkFactory = [script] { return new UpdateFixture::Network(script); };
        UpdateController controller(config);
        QWidget host; auto *layout = new QVBoxLayout(&host); auto *card = new UpdateCard(&host, &controller);
        layout->addWidget(card); layout->addStretch(); host.resize(1000, 400); host.show();
        QVERIFY(QTest::qWaitForWindowExposed(&host));
        auto *action = card->findChild<QAbstractButton *>("applicationUpdateActionButton");
        auto *status = card->findChild<QLabel *>("updateStatus");
        auto *preview = card->findChild<QAbstractButton *>("previewApplicationUpdateButton");
        auto *detail = dynamic_cast<ElidedLabel *>(card->findChild<QLabel *>("updateDetail"));
        QVERIFY(detail);
        auto *progress = card->findChild<QWidget *>("updateProgress");
        auto capture = [&](const QString &name) {
            QCoreApplication::processEvents();
            card->grab().save(QStringLiteral(FRAME_UPDATE_UI_OUTPUT) + '/' + name + (night?"-night.png":"-day.png"));
        };
        script->responses = {{200, envelope}};
        action->click(); QCOMPARE(controller.snapshot().state, State::Checking);
        QCOMPARE(status->text(), QString::fromUtf16(u"\u6b63\u5728\u68c0\u67e5")); QVERIFY(status->isVisible()); QVERIFY(!preview->isVisible());
        QTRY_VERIFY(!controller.snapshot().busy);
        QVERIFY(status->text().startsWith(QString::fromUtf16(u"\u53d1\u73b0\u65b0\u7248 v0.3-release")));
        QVERIFY(status->text().contains("1.00 MB")); QVERIFY(preview->isVisible()); QVERIFY(progress->isVisible());
        QCOMPARE(card->layout()->spacing(),Theme::dp(Theme::controlSpacing));
        QVERIFY(!detail->wordWrap());
        QCOMPARE(progress->mapTo(card,QPoint()).x(),detail->mapTo(card,QPoint()).x());
        QCOMPARE(progress->width(),detail->width());
        QVERIFY(progress->mapTo(card,QPoint()).y()>detail->mapTo(card,QPoint(0,detail->height())).y());
        capture("state-available");
        QVERIFY(status->mapTo(card, QPoint()).x() >= action->mapTo(card, QPoint(action->width(), 0)).x());
        QVERIFY(preview->mapTo(card, QPoint()).x() >= status->mapTo(card, QPoint(status->width(), 0)).x());
        QVERIFY(qAbs(preview->mapTo(card, QPoint(preview->width(), 0)).x() - (card->width() - card->contentLayout()->contentsMargins().right())) <= 1);
        bool downloadingVisible = false, verifyingVisible = false;
        UpdateFixture::Response partial{200, body}; partial.hold = true;
        partial.heldBytes=body.size()/2;partial.readyDelayMs=80;
        const auto downloadObservation=connect(&controller,&UpdateController::changed,&host,[&]{
            if(controller.snapshot().state!=State::Downloading||controller.snapshot().received<=0||downloadingVisible)return;
            downloadingVisible = action->text() == QString::fromUtf16(u"\u505c\u6b62\u4e0b\u8f7d") && action->isEnabled()
                && status->isVisible() && preview->isVisible() && detail->isVisible() && progress->isVisible();
            capture("state-downloading"); controller.cancel();
        });
        script->responses = {partial, {206, body.mid(partial.heldBytes), "bytes " + QByteArray::number(partial.heldBytes) + '-'
            + QByteArray::number(body.size() - 1) + '/' + QByteArray::number(body.size())}};
        action->click(); QTRY_VERIFY(!controller.snapshot().busy); QVERIFY(downloadingVisible);
        disconnect(downloadObservation);
        QCOMPARE(controller.snapshot().state, State::Paused);
        QVERIFY(detail->text().startsWith(QString::fromUtf16(u"\u5df2\u505c\u6b62  |  "))); capture("state-paused");
        connect(&controller, &UpdateController::changed, &host, [&] {
            if (controller.snapshot().state == State::Verifying) verifyingVisible = !action->isEnabled()
                && detail->text().startsWith(QString::fromUtf16(u"\u6b63\u5728\u6821\u9a8c  |  ")) && preview->isVisible();
        });
        action->click(); QTRY_VERIFY(!controller.snapshot().busy); QVERIFY(verifyingVisible);
        QCOMPARE(controller.snapshot().state, State::Ready); QVERIFY(!preview->isVisible());
        auto *completed = host.findChild<AppDialog *>("sharedDialogOverlay");
        QVERIFY(completed); QVERIFY(completed->isVisible());
        completed->close();
        QCOMPARE(status->text(), QString::fromUtf16(u"\u5df2\u4e0b\u8f7d")); capture("state-downloaded");
        config.installed.currentVersion = "0.3-release"; config.installed.currentReleaseId = QString(64, 'b');
        UpdateController current(config); auto *currentCard = new UpdateCard(&host, &current);
        delete layout->replaceWidget(card, currentCard); delete card;card=currentCard;
        script->responses = {{200, envelope}};
        auto *check = currentCard->findChild<QAbstractButton *>("applicationUpdateActionButton");
        check->click(); QTRY_VERIFY(!current.snapshot().busy);
        QCOMPARE(current.snapshot().state, State::Current);
        QCOMPARE(currentCard->findChild<QLabel *>("updateStatus")->text(), QString::fromUtf16(u"\u5df2\u662f\u6700\u65b0\u7248"));
        QVERIFY(currentCard->findChild<QLabel *>("updateStatus")->isVisible());
        QVERIFY(!currentCard->findChild<QAbstractButton *>("previewApplicationUpdateButton")->isVisible());
        QVERIFY(!currentCard->findChild<QWidget *>("updateProgress")->isVisible()); capture("state-current");
    }
    void progressTrackUsesSharedHeightAndRoundedFillAtEveryScale_data(){
        QTest::addColumn<int>("scale");QTest::addColumn<bool>("night");
        for(int scale:{85,100,150,200})for(bool night:{false,true})
            QTest::newRow(qPrintable(QString("%1-%2").arg(scale).arg(night)))<<scale<<night;
    }
    void progressTrackUsesSharedHeightAndRoundedFillAtEveryScale(){
        QFETCH(int,scale);QFETCH(bool,night);Theme::setScalePercent(scale);Theme::setDark(night);
        TaskProgress progress;progress.resize(Theme::dp(400),progress.sizeHint().height());
        progress.setProgress(50,100);progress.show();QVERIFY(QTest::qWaitForWindowExposed(&progress));
        const auto image=progress.grab().toImage();const qreal dpr=image.devicePixelRatio();
        const QColor rail=Theme::progressTrackColor(),fill=Theme::accent;
        const int y=qFloor(image.height()/2.);
        const auto early=image.pixelColor(qRound(Theme::dp(40)*dpr),y);
        const auto late=image.pixelColor(qRound(Theme::dp(100)*dpr),y);
        QVERIFY(qGray(early.rgb())>=qGray(fill.rgb()));
        QVERIFY(qGray(late.rgb())>qGray(early.rgb()));
        QCOMPARE(image.pixelColor(qRound(Theme::dp(300)*dpr),y).rgba(),rail.rgba());
        int painted=0;const int x=qRound(Theme::dp(300)*dpr);
        for(int row=0;row<image.height();++row)if(image.pixelColor(x,row).rgba()==rail.rgba())++painted;
        // Count fully covered pixels; two fractional antialiased edge pixels
        // must not be counted as an extra reduction in the track's height.
        const int solidHeight=qFloor((progress.height()+Theme::dp(8))*dpr/2)-qCeil((progress.height()-Theme::dp(8))*dpr/2);
        QVERIFY(qAbs(painted-solidHeight)<=1);
        QCOMPARE(progress.progressText(),QString("50%"));
        progress.setProgress(100,100);
        const auto full=progress.grab().toImage();
        QVERIFY(qGray(full.pixel(qRound(Theme::dp(300)*dpr),y))>qGray(late.rgb()));
        QVERIFY(progress.height()>=QFontMetrics(Theme::font(Theme::bodyFontPixels(),QFont::DemiBold)).height());
        const int textStart=image.width()-qCeil(QFontMetrics(Theme::font(Theme::bodyFontPixels(),QFont::DemiBold)).horizontalAdvance("100%")*dpr);
        int ink=0;for(int row=0;row<image.height();++row)for(int col=textStart;col<image.width();++col)
            if(image.pixelColor(col,row)==Theme::text)++ink;
        QVERIFY2(ink>0,"The shared progress percentage must be painted, not accessibility-only");
        progress.setProgress(1,0);QCOMPARE(progress.progressText(),QString(QChar(0x2026)));
        progress.setProgress((std::numeric_limits<qint64>::max)(),1);QCOMPARE(progress.progressText(),QString("100%"));
    }
    void offlineReadyViewRecreationAndSharedPreview() {
        UpdateController controller(options());
        QFile fixture(QStringLiteral(FRAME_UPDATE_CLIENT_FIXTURE)); QVERIFY(fixture.open(QIODevice::ReadOnly));
        const auto value = QJsonDocument::fromJson(fixture.readAll()).object();
        QFile manifest(m_root.filePath("manifest.json")), archive(m_root.filePath("archive.7z"));
        QVERIFY(manifest.open(QIODevice::WriteOnly)); manifest.write(QJsonDocument(value.value("envelope").toObject()).toJson()); manifest.close();
        QVERIFY(archive.open(QIODevice::WriteOnly)); archive.write(QByteArray(1024 * 1024 + 7, 'x')); archive.close();
        QVERIFY(controller.importOffline(manifest.fileName(), archive.fileName())); QTRY_VERIFY(!controller.snapshot().busy);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Ready);
        for (int cycle = 0; cycle < 12; ++cycle) {
            QPointer<UpdateCard> card = new UpdateCard(nullptr, &controller);
            QCOMPARE(card->findChild<QAction *>("applicationUpdateAction")->text(), QString::fromUtf16(u"\u91cd\u542f\u8f6f\u4ef6\u66f4\u65b0"));
            QVERIFY(card->findChild<QAbstractButton *>("previewApplicationUpdateButton")->isHidden());
            delete card; QVERIFY(card.isNull());
        }
        FramelessWindow host; auto *card = new UpdateCard(nullptr, &controller); host.setContent(card);
        host.resize(760, 500); host.show(); QVERIFY(QTest::qWaitForWindowExposed(&host));
        card->findChild<QAction *>("previewApplicationUpdate")->trigger();
        auto *children = ChildWindowHost::forOwner(&host); QCOMPARE(children->windowCount(), 0);
        auto script = std::make_shared<UpdateFixture::Script>();
        auto config = options(); config.manifestUrl = QUrl("https://updates.invalid/manifest");
        config.route = [](const QUrl &) { return QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", 8119); };
        config.networkFactory = [script] { return new UpdateFixture::Network(script); };
        script->responses = {{200, QJsonDocument(value.value("envelope").toObject()).toJson()}};
        UpdateController available(config);
        QVERIFY(available.check()); QTRY_VERIFY(!available.snapshot().busy);
        auto *availableCard = new UpdateCard(nullptr, &available); host.setContent(availableCard);
        availableCard->findChild<QAction *>("previewApplicationUpdate")->trigger();
        QCOMPARE(children->windowCount(), 1);
        FramelessWindow *preview = nullptr;
        for (auto *widget : QApplication::topLevelWidgets())
            if (widget->property("childWindowKey").toString() == "update-preview") preview = dynamic_cast<FramelessWindow *>(widget);
        QVERIFY(preview); MarkdownView *notes = nullptr;
        for (auto *view : preview->findChildren<QTextBrowser *>())
            if (auto *markdown = dynamic_cast<MarkdownView *>(view)) notes = markdown;
        QVERIFY(notes);
        QVERIFY(dynamic_cast<ReleaseNotesView *>(notes));
        QVERIFY(notes->toPlainText().contains("Resume"));
        QPointer<FramelessWindow> retired = preview; preview->close(); QTRY_VERIFY(retired.isNull());
        QCOMPARE(children->windowCount(), 0);
        QCOMPARE(controller.snapshot().state, UpdateSnapshot::State::Ready);
    }
};
#include "helpers/widget_test_entry.h"
FRAME_WIDGET_TEST_MAIN(UpdateUiTest)
#include "update_ui_test.moc"
