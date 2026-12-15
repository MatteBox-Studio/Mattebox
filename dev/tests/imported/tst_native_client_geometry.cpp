#include <QtTest/QTest>
#include "native_client_geometry_win.h"

class NativeClientGeometryTest : public QObject {
    Q_OBJECT
private slots:
    void handoffSurvivesMinimizeAndDrag()
    {
        NativeClientGeometryState state;
        const QRect work(0, 0, 1920, 1150);
        const QRect maximized(-9, -9, 1938, 1168);
        const QRect normal(205, 231, 1126, 783);
        QCOMPARE(state.constrain(normal, work, false, false), normal);
        QCOMPARE(state.constrain(maximized, work, true, false), work);
        QCOMPARE(state.constrain(maximized, work, false, true), work);
        const QRect minimized(-32000, -32000, 199, 34);
        QCOMPARE(state.constrain(minimized, work, false, true), minimized);
        QCOMPARE(state.constrain(minimized, work, true, false), minimized);
        QCOMPARE(state.constrain(maximized, work, true, false), work);
        QCOMPARE(state.constrain(maximized, work, false, false), work);
        QCOMPARE(state.constrain(maximized, work, false, false), work);
        QCOMPARE(state.constrain(normal, work, false, false), normal);
        QCOMPARE(state.constrain(maximized, work, false, false), maximized);
    }
    void changedMonitorAndResetDoNotReuseOldFrame()
    {
        NativeClientGeometryState state;
        const QRect work(-1920, 0, 1920, 1080);
        const QRect maximized(-1929, -9, 1938, 1098);
        QCOMPARE(state.constrain(maximized, work, true, false), work);
        const QRect otherWork(0, 0, 1920, 1080);
        QCOMPARE(state.constrain(maximized, otherWork, false, false), maximized);
        QCOMPARE(state.constrain(maximized, work, false, false), maximized);
        QCOMPARE(state.constrain(maximized, work, true, false), work);
        state.reset();
        QCOMPARE(state.constrain(maximized, work, false, false), maximized);
        const QRect oversized(-100, -100, 2200, 1300);
        QCOMPARE(state.constrain(oversized, work, false, false), oversized);
    }
};
QTEST_GUILESS_MAIN(NativeClientGeometryTest)
#include "tst_native_client_geometry.moc"
