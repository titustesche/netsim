#include "testutil.h"

using namespace sim;
using namespace testutil;

struct PingLog {
    std::vector<ProbeResult> probes;
    int sent = -1, received = -1;
    int finishedCalls = 0;
    void attach(PingProcess &p)
    {
        p.onProbe = [this](const ProbeResult &r) { probes.push_back(r); };
        p.onFinished = [this](int s, int r, Time, Time, Time) { sent = s; received = r; ++finishedCalls; };
    }
    int count(ProbeResult::Status s) const
    {
        int n = 0;
        for (const auto &p : probes)
            n += p.status == s;
        return n;
    }
};

class TestProcesses : public QObject {
    Q_OBJECT
private slots:
    void pingAcrossRouters()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.pc1), ip("10.0.4.10"), 4);
        PingLog log;
        log.attach(ping);
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QVERIFY(ping.finished());
        QCOMPARE(log.count(ProbeResult::Reply), 4);
        QCOMPARE(log.sent, 4);
        QCOMPARE(log.received, 4);
        QCOMPARE(log.finishedCalls, 1);
        QCOMPARE(log.probes[0].from, ip("10.0.4.10"));
        QCOMPARE(log.probes[0].ttl, 125);
        QVERIFY(log.probes[0].rtt > log.probes[1].rtt); // first one paid for ARP
        QCOMPARE(log.probes[1].rtt, 8 * kLinkDelay);
    }
    void pingTimeouts()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.pc1), ip("10.0.1.99"), 4);
        PingLog log;
        log.attach(ping);
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(log.count(ProbeResult::Timeout), 4);
        QCOMPARE(log.received, 0);
        QCOMPARE(l.t.sim().now(), 8 * kSec);
    }
    void pingInterval()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.pc1), ip("10.0.1.1"), 4, kProbeTimeout, kSec);
        PingLog log;
        log.attach(ping);
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(log.received, 4);
        QVERIFY(l.t.sim().now() >= 3 * kSec);
        QVERIFY(l.t.sim().now() < 4 * kSec);
    }
    void pingUnreachable()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.pc1), ip("172.16.0.1"), 4);
        PingLog log;
        log.attach(ping);
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(log.count(ProbeResult::Unreachable), 4);
        QCOMPARE(log.probes[0].from, ip("10.0.1.1"));
        QCOMPARE(log.received, 0);
    }
    void pingSelf()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.pc1), ip("10.0.1.10"), 4);
        PingLog log;
        log.attach(ping);
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(log.count(ProbeResult::Reply), 4);
        QCOMPARE(log.probes[0].rtt, Time(0));
    }
    void pingBroadcastAddress()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.pc1), ip("10.0.1.255"), 4);
        PingLog log;
        log.attach(ping);
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(log.count(ProbeResult::Timeout), 4);
    }
    void pingFromRouter()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.r1), ip("10.0.4.10"), 5);
        PingLog log;
        log.attach(ping);
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        // Source is 10.0.2.1, which PC2's side can route back to.
        QCOMPARE(log.received, 5);
    }
    void pingFromDeviceWithoutIpFinishesImmediately()
    {
        Topology t;
        Device *sw = t.addDevice(DeviceKind::Hub);
        PingProcess ping(ipHostOf(*sw), ip("10.0.0.1"), 4);
        PingLog log;
        log.attach(ping);
        ping.start();
        QVERIFY(ping.finished());
        QCOMPARE(log.sent, 0);
    }
    void cancel()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.pc1), ip("10.0.1.99"), 4);
        PingLog log;
        log.attach(ping);
        ping.start();
        l.t.sim().runUntil(3 * kSec); // one timeout reported, second outstanding
        ping.cancel();
        ping.cancel();
        QCOMPARE(log.finishedCalls, 1);
        QCOMPARE(log.sent, 1);
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(log.probes.size()), 1);
    }
    void traceroute()
    {
        ThreeRouterLab l;
        TracerouteProcess tr(ipHostOf(*l.pc1), ip("10.0.4.10"));
        std::vector<TracerouteProcess::Hop> hops;
        int reached = -1;
        tr.onHop = [&](const TracerouteProcess::Hop &h) { hops.push_back(h); };
        tr.onFinished = [&](bool r) { reached = r; };
        tr.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(reached, 1);
        QCOMPARE(int(hops.size()), 4);
        const char *expected[] = {"10.0.1.1", "10.0.2.2", "10.0.3.2", "10.0.4.10"};
        for (int i = 0; i < 4; ++i) {
            QCOMPARE(hops[size_t(i)].ttl, i + 1);
            QCOMPARE(int(hops[size_t(i)].probes.size()), 3);
            for (const ProbeResult &p : hops[size_t(i)].probes)
                QCOMPARE(p.from, ip(expected[i]));
        }
        QCOMPARE(hops[0].probes[0].status, ProbeResult::TtlExpired);
        QCOMPARE(hops[3].probes[0].status, ProbeResult::Reply);
    }
    void tracerouteBlackHole()
    {
        ThreeRouterLab l;
        TracerouteProcess tr(ipHostOf(*l.pc1), ip("10.0.4.99")); // routed, but nobody home
        std::vector<TracerouteProcess::Hop> hops;
        int reached = -1;
        tr.onHop = [&](const TracerouteProcess::Hop &h) { hops.push_back(h); };
        tr.onFinished = [&](bool r) { reached = r; };
        tr.start();
        QVERIFY(l.t.sim().runUntilIdle(300 * kSec));
        QCOMPARE(reached, 0);
        QCOMPARE(int(hops.size()), 30);
        QCOMPARE(hops[2].probes[0].status, ProbeResult::TtlExpired);
        QCOMPARE(hops[3].probes[0].status, ProbeResult::Timeout);
        QCOMPARE(hops[29].probes[2].status, ProbeResult::Timeout);
    }
    void tracerouteUnreachableStops()
    {
        ThreeRouterLab l;
        TracerouteProcess tr(ipHostOf(*l.pc1), ip("172.16.0.1"));
        std::vector<TracerouteProcess::Hop> hops;
        int reached = -1;
        tr.onHop = [&](const TracerouteProcess::Hop &h) { hops.push_back(h); };
        tr.onFinished = [&](bool r) { reached = r; };
        tr.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(reached, 0);
        // TTL is checked before the route lookup, so hop 1 is the router itself and
        // the second probe (TTL 2) is the one that finds there is no route.
        QCOMPARE(int(hops.size()), 2);
        QCOMPARE(hops[0].probes[0].status, ProbeResult::TtlExpired);
        QCOMPARE(hops[1].probes[0].status, ProbeResult::Unreachable);
        QCOMPARE(hops[1].probes[0].from, ip("10.0.1.1"));
    }
    void deviceRemovedMidPing()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.pc1), ip("10.0.4.10"), 4, kProbeTimeout, kSec);
        PingLog log;
        log.attach(ping);
        ping.onProbe = [&](const ProbeResult &r) {
            log.probes.push_back(r);
            if (log.probes.size() == 1)
                l.t.removeDevice(l.r2->id());
        };
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(log.count(ProbeResult::Reply), 1);
        QCOMPARE(int(log.probes.size()), 4);
        QCOMPARE(log.received, 1);
        QCOMPARE(int(l.t.devices().size()), 4);
    }
    void pingingPcRemovedMidPing()
    {
        ThreeRouterLab l;
        PingLog log;
        {
            PingProcess ping(ipHostOf(*l.pc1), ip("10.0.4.10"), 4, kProbeTimeout, kSec);
            log.attach(ping);
            ping.start();
            l.t.sim().runUntil(500 * kMs);
        } // process destroyed first, as the owning terminal session would
        l.t.removeDevice(l.pc1->id());
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(log.probes.size()), 1);
        QCOMPARE(log.finishedCalls, 0);
    }
    void cableRemovedMidPing()
    {
        ThreeRouterLab l;
        PingProcess ping(ipHostOf(*l.pc1), ip("10.0.4.10"), 4, kProbeTimeout, kSec);
        PingLog log;
        log.attach(ping);
        ping.onProbe = [&](const ProbeResult &r) {
            log.probes.push_back(r);
            if (log.probes.size() == 2)
                l.t.removeLink(l.pc1->nic().link->id);
        };
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(log.count(ProbeResult::Reply), 2);
        QCOMPARE(log.count(ProbeResult::Timeout), 2);
    }
};

QTEST_APPLESS_MAIN(TestProcesses)
#include "tst_processes.moc"
