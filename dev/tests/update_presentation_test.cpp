#include <QtTest>
#include "runtime/update/update_presentation.h"
using namespace UpdateProtocol;
class UpdatePresentationTest final : public QObject {
    Q_OBJECT
    static UpdateSnapshot candidate(UpdateSnapshot::State state) {
        UpdateSnapshot value; value.state = state;
        value.release.updateAvailable = true; value.release.latestVersion = "0.3-release";
        value.release.notes = "New functionality"; value.release.asset.size = 1234;
        return value;
    }
private slots:
    void cachedVerificationIsNotADownloadSession(){
        UpdateSnapshot value;value.state=UpdateSnapshot::State::Verifying;value.busy=true;value.restoringCachedState=true;
        const auto restoring=presentUpdate(value);QVERIFY(!restoring.attention);QVERIFY(!restoring.navigationActivity);QVERIFY(!restoring.noticeEligible);
        QVERIFY(restoring.actionActivity);
        value=candidate(UpdateSnapshot::State::Verifying);QVERIFY(presentUpdate(value).navigationActivity);
    }
    void candidateAuthorizationStatusDoesNotReplacePublicActionsOrRaiseNotices(){
        for(const auto access:{CandidateAccess::Unknown,CandidateAccess::Authorized,CandidateAccess::MissingCode,
                               CandidateAccess::InvalidCode,CandidateAccess::NoActiveCandidate})
          for(bool manual:{false,true})for(bool newer:{false,true}){
            auto value=candidate(newer?UpdateSnapshot::State::Available:UpdateSnapshot::State::Current);
            value.release.updateAvailable=newer;value.candidateAccess=access;value.manualCheckActive=manual;
            const auto view=presentUpdate(value);
            auto ordinary=value;ordinary.candidateAccess=CandidateAccess::Unknown;
            const auto expected=presentUpdate(ordinary);
            QCOMPARE(view.statusText,expected.statusText);
            QCOMPARE(view.buttonText,expected.buttonText);
            QCOMPARE(view.detailText,expected.detailText);
            QCOMPARE(view.command,newer?UpdatePresentation::Command::Download:UpdatePresentation::Command::Check);
            QCOMPARE(view.noticeEligible,newer);QVERIFY(view.buttonEnabled);QVERIFY(!view.error);
            if(newer)QVERIFY(view.statusText.contains(value.release.latestVersion));
          }
    }
    void attentionActivityAndNoticeUseOneStateMatrix(){
        using State=UpdateSnapshot::State;
        for(auto state:{State::Disabled,State::Idle,State::Checking,State::Current,State::Available,
            State::Downloading,State::Verifying,State::Paused,State::Ready,State::Maintenance,
            State::Failed,State::Preparing,State::Refreshing})
          for(bool newer:{false,true})for(bool busy:{false,true})for(bool manual:{false,true}){
            auto value=candidate(state);value.release.updateAvailable=newer;value.busy=busy;value.manualCheckActive=manual;
            const auto view=presentUpdate(value);
            const bool downloading=state==State::Downloading||state==State::Verifying;
            const bool attention=state!=State::Disabled&&state!=State::Maintenance&&(newer||downloading||state==State::Ready);
            QCOMPARE(view.attention,attention);
            QCOMPARE(view.actionActivity,state!=State::Disabled&&(busy||manual));
            QCOMPARE(view.navigationActivity,attention&&downloading);
            QCOMPARE(view.noticeEligible,attention&&!downloading&&state!=State::Ready);
          }
    }
    void downloadDetailGroupsHaveConsistentBreathingRoom(){
        auto value=candidate(UpdateSnapshot::State::Downloading);
        value.release.asset.size=1024*1024;value.received=256*1024;
        value.bytesPerSecond=256*1024;
        for(auto state:{UpdateSnapshot::State::Downloading,UpdateSnapshot::State::Verifying,
                       UpdateSnapshot::State::Paused,UpdateSnapshot::State::Ready}){
            value.state=state;
            const auto groups=presentUpdate(value).detailText.split("  |  ");
            QCOMPARE(groups.size(),state==UpdateSnapshot::State::Downloading?3:2);
            QCOMPARE(groups[1],QString("256 KB/1.00 MB"));
            QVERIFY(!presentUpdate(value).detailText.contains('%'));
            if(groups.size()==3)QCOMPARE(groups[2],QString::fromUtf16(u"\u5269\u4f59 3\u79d2"));
        }
    }
    void remainingTimeUsesTheReferenceBoundariesAndDisappearsWhenStopped(){
        auto value=candidate(UpdateSnapshot::State::Downloading);value.bytesPerSecond=1;
        for(const auto &entry:QList<QPair<qint64,QString>>{{1,QString::fromUtf16(u"1\u79d2")},
            {59,QString::fromUtf16(u"59\u79d2")},{60,QString::fromUtf16(u"1\u52060\u79d2")},
            {61,QString::fromUtf16(u"1\u52061\u79d2")},{3600,QString::fromUtf16(u"1\u5c0f\u65f60\u5206")},
            {3660,QString::fromUtf16(u"1\u5c0f\u65f61\u5206")}}){
            value.release.asset.size=entry.first;
            QVERIFY(presentUpdate(value).detailText.endsWith(QString::fromUtf16(u"  |  \u5269\u4f59 ")+entry.second));
        }
        for(auto state:{UpdateSnapshot::State::Paused,UpdateSnapshot::State::Verifying,UpdateSnapshot::State::Ready}){
            value.state=state;QVERIFY(!presentUpdate(value).detailText.contains(QString::fromUtf16(u"\u5269\u4f59")));
        }
        value.state=UpdateSnapshot::State::Downloading;value.bytesPerSecond=0;
        QVERIFY(!presentUpdate(value).detailText.contains(QString::fromUtf16(u"\u5269\u4f59")));
        value.bytesPerSecond=5;value.release.asset.size=298;
        QVERIFY(presentUpdate(value).detailText.endsWith(QString::fromUtf16(u"1\u52060\u79d2")));
        for(const auto &entry:QList<QPair<qint64,QString>>{{1,QString::fromUtf16(u"1\u79d2")},
            {301,QString::fromUtf16(u"1\u52061\u79d2")},
            {17996,QString::fromUtf16(u"1\u5c0f\u65f60\u5206")}}){
            value.release.asset.size=entry.first;
            QVERIFY(presentUpdate(value).detailText.endsWith(QString::fromUtf16(u"  |  \u5269\u4f59 ")+entry.second));
        }
    }
    void automaticCheckRemainsManuallyJoinable() {
        UpdateSnapshot value;value.state=UpdateSnapshot::State::Checking;value.busy=true;
        const auto automatic=presentUpdate(value);
        QVERIFY(automatic.buttonEnabled);QCOMPARE(automatic.command,UpdatePresentation::Command::Check);
        value.manualCheckActive=true;
        QVERIFY(!presentUpdate(value).buttonEnabled);
    }
    void previewRequiresDiscoveryAndNonemptyNotesInEveryState() {
        using State = UpdateSnapshot::State;
        const State states[] = {State::Disabled, State::Idle, State::Checking,
            State::Current, State::Available, State::Downloading, State::Verifying,
            State::Paused, State::Ready, State::Maintenance, State::Failed,
            State::Preparing, State::Refreshing};
        for (const auto state : states) {
            for (const bool newer : {false, true}) {
                for (const bool manual : {false, true}) {
                    for (const bool notes : {false, true}) {
                        auto value = candidate(state);
                        value.release.updateAvailable = newer;
                        value.manualCheckActive = manual;
                        value.release.notes = notes ? "Release notes" : " \n\t";
                        const auto visible = presentUpdate(value);
                        const bool discovery = state == State::Available || state == State::Paused
                            || state == State::Downloading || state == State::Verifying
                            || (state == State::Checking && !manual);
                        QCOMPARE(visible.previewVisible, newer && notes && discovery);
                    }
                }
            }
        }
    }
    void unavailableServiceKeepsClickableCheckWithoutStartingNetworkOperations() {
        UpdateSnapshot value;
        auto visible = presentUpdate(value);
        QVERIFY(visible.buttonVisible); QVERIFY(visible.buttonEnabled);
        QCOMPARE(visible.command, UpdatePresentation::Command::Check);
        QVERIFY(!visible.statusText.isEmpty());
        QVERIFY(!visible.progressVisible); QVERIFY(!visible.previewVisible);
        value.state = UpdateSnapshot::State::Idle; visible = presentUpdate(value);
        QVERIFY(visible.buttonVisible); QVERIFY(visible.buttonEnabled);
        QCOMPARE(visible.buttonText, QString::fromUtf16(u"\u68c0\u67e5\u66f4\u65b0"));
        QVERIFY(visible.statusText.isEmpty()); QVERIFY(!visible.progressVisible); QVERIFY(!visible.previewVisible);
    }
    void oneActionFollowsTheReferenceStateMatrix_data() {
        QTest::addColumn<int>("state"); QTest::addColumn<QString>("button");
        QTest::addColumn<bool>("busy"); QTest::addColumn<bool>("enabled");
        QTest::addColumn<bool>("preview"); QTest::addColumn<bool>("progress");
        using State = UpdateSnapshot::State;
        QTest::newRow("available") << int(State::Available) << QString::fromUtf16(u"\u4e0b\u8f7d\u66f4\u65b0") << false << true << true << true;
        QTest::newRow("downloading") << int(State::Downloading) << QString::fromUtf16(u"\u505c\u6b62\u4e0b\u8f7d") << true << true << true << true;
        QTest::newRow("verifying") << int(State::Verifying) << QString::fromUtf16(u"\u6821\u9a8c\u4e2d") << true << false << true << true;
        QTest::newRow("paused") << int(State::Paused) << QString::fromUtf16(u"\u4e0b\u8f7d\u66f4\u65b0") << false << true << true << true;
        QTest::newRow("downloaded") << int(State::Ready) << QString::fromUtf16(u"\u91cd\u542f\u8f6f\u4ef6\u66f4\u65b0") << false << true << false << true;
        QTest::newRow("maintenance") << int(State::Maintenance) << QString::fromUtf16(u"\u91cd\u65b0\u68c0\u67e5") << false << true << false << false;
        QTest::newRow("preparing") << int(State::Preparing) << QString::fromUtf16(u"\u51c6\u5907\u66f4\u65b0\u4e2d") << true << false << false << true;
        QTest::newRow("restart-refresh") << int(State::Refreshing) << QString::fromUtf16(u"\u68c0\u67e5\u4e2d") << true << false << false << true;
        QTest::newRow("download-error") << int(State::Failed) << QString::fromUtf16(u"\u91cd\u65b0\u68c0\u67e5") << false << true << false << true;
    }
    void oneActionFollowsTheReferenceStateMatrix() {
        QFETCH(int, state); QFETCH(QString, button); QFETCH(bool, busy); QFETCH(bool, enabled); QFETCH(bool, preview); QFETCH(bool, progress);
        auto value = candidate(UpdateSnapshot::State(state)); value.busy = busy;
        const auto visible = presentUpdate(value);
        QCOMPARE(visible.buttonText, button); QCOMPARE(visible.buttonEnabled, enabled);
        QCOMPARE(visible.previewVisible, preview); QCOMPARE(visible.progressVisible, progress);
    }
    void manualCheckSuppressesDiscoveryAndPreviewButNotRetainedProgress() {
        auto value = candidate(UpdateSnapshot::State::Checking); value.manualCheckActive = true; value.busy = true;
        auto visible = presentUpdate(value);
        QCOMPARE(visible.statusText, QString::fromUtf16(u"\u6b63\u5728\u68c0\u67e5"));
        QCOMPARE(visible.buttonText, QString::fromUtf16(u"\u68c0\u67e5\u4e2d"));
        QVERIFY(!visible.previewVisible); QVERIFY(visible.progressVisible); QVERIFY(!visible.buttonEnabled);
        value.manualCheckActive = false; visible = presentUpdate(value);
        QVERIFY(visible.statusText.startsWith(QString::fromUtf16(u"\u53d1\u73b0\u65b0\u7248"))); QVERIFY(visible.previewVisible);
    }
    void currentFailuresNotesAndDownloadDetailMatchReference() {
        UpdateSnapshot value; value.state = UpdateSnapshot::State::Current;
        auto visible = presentUpdate(value);
        QCOMPARE(visible.statusText, QString::fromUtf16(u"\u5df2\u662f\u6700\u65b0\u7248"));
        QVERIFY(!visible.progressVisible); QVERIFY(!visible.previewVisible);
        value.state = UpdateSnapshot::State::Failed; value.checkFailed = true;
        QCOMPARE(presentUpdate(value).statusText, QString::fromUtf16(u"\u68c0\u67e5\u5931\u8d25"));
        value.networkFailed = true;
        QCOMPARE(presentUpdate(value).statusText, QString::fromUtf16(u"\u68c0\u67e5\u5931\u8d25\uff0c\u6ca1\u6709\u7f51\u7edc\u5662\uff5e"));
        value = candidate(UpdateSnapshot::State::Available); value.release.notes = "  \n";
        QVERIFY(!presentUpdate(value).previewVisible);
        value = candidate(UpdateSnapshot::State::Paused);
        QVERIFY(presentUpdate(value).detailText.startsWith(QString::fromUtf16(u"\u5df2\u505c\u6b62  |  0 B/")));
        value.state = UpdateSnapshot::State::Verifying;
        QVERIFY(presentUpdate(value).detailText.startsWith(QString::fromUtf16(u"\u6b63\u5728\u6821\u9a8c  |  ")));
        value.state = UpdateSnapshot::State::Ready; value.error = "deployment error";
        QCOMPARE(presentUpdate(value).statusText, updateErrorMessage(value.error));
        QVERIFY(!presentUpdate(value).statusText.contains("deployment error"));
        QCOMPARE(presentUpdate(value).command, UpdatePresentation::Command::Restart);
    }
};
QTEST_GUILESS_MAIN(UpdatePresentationTest)
#include "update_presentation_test.moc"
