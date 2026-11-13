#include "core/simulator.h"

#include <QtTest>

using namespace sim;

class TestSimulator : public QObject {
    Q_OBJECT
private slots:
    void ordering()
    {
        Simulator s;
        QStringList order;
        s.schedule(30, 1, [&] { order << "c"; });
        s.schedule(10, 1, [&] { order << "a"; });
        s.schedule(10, 1, [&] { order << "a2"; });
        s.schedule(20, 1, [&] { order << "b"; });
        QVERIFY(s.runUntilIdle());
        QCOMPARE(order, QStringList({"a", "a2", "b", "c"}));
        QCOMPARE(s.now(), Time(30));
        QVERIFY(!s.hasPending());
        QCOMPARE(s.nextEventTime(), Time(-1));
    }
    void cancelOwner()
    {
        Simulator s;
        int a = 0, b = 0;
        auto o1 = s.newOwner(), o2 = s.newOwner();
        s.schedule(10, o1, [&] { ++a; });
        s.schedule(20, o2, [&] { ++b; });
        s.schedule(30, o1, [&] { ++a; });
        s.cancelOwner(o1);
        s.runUntilIdle();
        QCOMPARE(a, 0);
        QCOMPARE(b, 1);
        // A cancelled owner can schedule again without resurrecting old events.
        s.schedule(5, o1, [&] { ++a; });
        s.runUntilIdle();
        QCOMPARE(a, 1);
    }
    void cancelThenRescheduleKeepsOldEventsDead()
    {
        Simulator s;
        int old = 0, fresh = 0;
        auto o = s.newOwner(), other = s.newOwner();
        s.schedule(1, other, [] {});
        s.schedule(50, o, [&] { ++old; });
        s.cancelOwner(o);
        s.schedule(10, o, [&] { ++fresh; });
        s.runUntilIdle();
        QCOMPARE(old, 0);
        QCOMPARE(fresh, 1);
    }
    void runUntil()
    {
        Simulator s;
        int n = 0;
        s.schedule(10, 1, [&] { ++n; s.schedule(0, 1, [&] { ++n; }); });
        s.schedule(100, 1, [&] { ++n; });
        QCOMPARE(s.runUntil(50), 2);
        QCOMPARE(n, 2);
        QCOMPARE(s.now(), Time(50));
        QCOMPARE(s.nextEventTime(), Time(100));
    }
    void runUntilBudget()
    {
        Simulator s;
        int n = 0;
        for (int i = 0; i < 10; ++i)
            s.schedule(50, 1, [&] { ++n; });
        QCOMPARE(s.runUntil(100, 3), 3);
        QCOMPARE(n, 3);
        QCOMPARE(s.now(), Time(50));
        QVERIFY(s.hasPending());
    }
    void runUntilIdleCap()
    {
        Simulator s;
        std::function<void()> again = [&] { s.schedule(kMs, 1, again); };
        s.schedule(0, 1, again);
        QVERIFY(!s.runUntilIdle(kSec));
        QVERIFY(s.now() <= kSec);
        QVERIFY(s.hasPending());
    }
    void trace()
    {
        Simulator s;
        int seen = 0;
        s.onTrace = [&](const TraceEntry &) { ++seen; };
        s.schedule(7, 1, [&] { s.trace({}); s.trace({}); });
        s.runUntilIdle();
        QCOMPARE(seen, 2);
        QCOMPARE(int(s.traceLog().size()), 2);
        QCOMPARE(s.traceLog()[0].id, 1);
        QCOMPARE(s.traceLog()[1].id, 2);
        QCOMPARE(s.traceLog()[0].time, Time(7));
        for (int i = 0; i < Simulator::kMaxTraceEntries + 5; ++i)
            s.trace({});
        QCOMPARE(int(s.traceLog().size()), Simulator::kMaxTraceEntries);
        s.clearTrace();
        QVERIFY(s.traceLog().empty());
    }
};

QTEST_APPLESS_MAIN(TestSimulator)
#include "tst_simulator.moc"
