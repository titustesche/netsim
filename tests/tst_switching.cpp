#include "testutil.h"

using namespace sim;
using namespace testutil;

// Bare layer 2 endpoint that records what it receives.
class TestHost : public Device {
public:
    TestHost(Topology &t) : Device(t, 1000 + int(t.devices().size()), *defaultModel(DeviceKind::Pc)) { addInterface("eth0", true); }
    std::vector<EthernetFrame> received;
    void receive(Interface &, const EthernetFrame &frame) override { received.push_back(frame); }
    Interface &nic() { return *interfaces().front(); }
    void sendTo(MacAddress dst)
    {
        EthernetFrame f;
        f.src = nic().mac;
        f.dst = dst;
        f.payload = ArpPacket{};
        send(nic(), f);
    }
};

class TestSwitching : public QObject {
    Q_OBJECT
    struct Lab {
        Topology t;
        Switch *sw;
        TestHost a{t}, b{t}, c{t};
        Lab()
        {
            sw = addSwitch(t);
            t.connect(a.nic(), port(sw, 0));
            t.connect(b.nic(), port(sw, 1));
            t.connect(c.nic(), port(sw, 2));
        }
    };
private slots:
    void floodsBroadcast()
    {
        Lab l;
        l.a.sendTo(MacAddress::broadcast());
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(l.a.received.size()), 0);
        QCOMPARE(int(l.b.received.size()), 1);
        QCOMPARE(int(l.c.received.size()), 1);
        QCOMPARE(countTrace(l.t, TraceAction::Flooded), 2);
    }
    void learnsAndForwards()
    {
        Lab l;
        l.a.sendTo(MacAddress::broadcast());
        l.t.sim().runUntilIdle();
        l.b.sendTo(l.a.nic().mac);
        l.t.sim().runUntilIdle();
        QCOMPARE(int(l.a.received.size()), 1);
        QCOMPARE(int(l.c.received.size()), 1); // only the earlier broadcast
        const auto table = l.sw->macTable();
        QCOMPARE(int(table.size()), 2);
        QCOMPARE(table[0].mac, l.a.nic().mac);
        QCOMPARE(table[0].port, &port(l.sw, 0));
        QCOMPARE(table[1].mac, l.b.nic().mac);
        QCOMPARE(table[1].port, &port(l.sw, 1));
        QCOMPARE(countTrace(l.t, TraceAction::Forwarded), 1);
    }
    void unknownUnicastFloods()
    {
        Lab l;
        l.a.sendTo(l.c.nic().mac);
        l.t.sim().runUntilIdle();
        QCOMPARE(int(l.b.received.size()), 1);
        QCOMPARE(int(l.c.received.size()), 1);
    }
    void ageing()
    {
        Lab l;
        l.a.sendTo(MacAddress::broadcast());
        l.t.sim().runUntilIdle();
        QCOMPARE(int(l.sw->macTable().size()), 1);
        l.t.sim().runUntil(l.t.sim().now() + 301 * kSec);
        QCOMPARE(int(l.sw->macTable().size()), 0);
    }
    void unplugFlushes()
    {
        Lab l;
        l.a.sendTo(MacAddress::broadcast());
        l.t.sim().runUntilIdle();
        l.t.removeLink(l.a.nic().link->id);
        QCOMPARE(int(l.sw->macTable().size()), 0);
    }
    void downInterfaceDrops()
    {
        Lab l;
        l.a.setAdminUp(l.a.nic(), false);
        l.a.sendTo(MacAddress::broadcast());
        l.t.sim().runUntilIdle();
        QVERIFY(hasDrop(l.t, "interface down"));
        QCOMPARE(int(l.b.received.size()), 0);
        // Far end down is also "not up".
        l.a.setAdminUp(l.a.nic(), true);
        l.sw->setAdminUp(port(l.sw, 0), false);
        QVERIFY(!l.a.nic().isUp());
    }
    void removeLinkInFlight()
    {
        Lab l;
        l.a.sendTo(MacAddress::broadcast());
        l.t.removeLink(l.a.nic().link->id);
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(l.b.received.size()), 0);
    }
    void removeDeviceInFlight()
    {
        Topology t;
        Switch *s1 = addSwitch(t);
        Switch *s2 = addSwitch(t);
        TestHost a{t};
        t.connect(a.nic(), port(s1, 0));
        t.connect(port(s1, 1), port(s2, 0));
        a.sendTo(MacAddress::broadcast());
        t.sim().runUntil(kLinkDelay); // frame now travelling s1 -> s2
        t.removeDevice(s2->id());
        QVERIFY(t.sim().runUntilIdle());
        QCOMPARE(int(t.links().size()), 1);
        QVERIFY(!port(s1, 1).link);
    }
    void connectErrors()
    {
        Lab l;
        QCOMPARE(l.t.connect(l.a.nic(), port(l.sw, 5)).error, QString("Interface already connected"));
        QCOMPARE(l.t.connect(port(l.sw, 5), port(l.sw, 6)).error, QString("Cannot connect a device to itself"));
    }
    void hostnames()
    {
        Topology t;
        Device *p1 = t.addDevice(DeviceKind::Pc);
        Device *p2 = t.addDevice(DeviceKind::Pc);
        Device *r1 = t.addDevice(DeviceKind::Router);
        QCOMPARE(p1->hostname, QString("PC1"));
        QCOMPARE(p2->hostname, QString("PC2"));
        QCOMPARE(r1->hostname, QString("Router1"));
        t.removeDevice(p1->id());
        QCOMPARE(t.addDevice(DeviceKind::Pc)->hostname, QString("PC1"));
        QCOMPARE(addSwitch(t)->interfaces().size(), size_t(26));
        QCOMPARE(addSwitch(t)->interfaces()[24]->name, QString("GigabitEthernet0/1"));
        QVERIFY(p2->interfaces()[0]->mac != r1->interfaces()[0]->mac);
    }
    void loopDoesNotHang()
    {
        Topology t;
        Switch *s1 = addSwitch(t);
        Switch *s2 = addSwitch(t);
        TestHost a{t};
        t.connect(a.nic(), port(s1, 0));
        t.connect(port(s1, 1), port(s2, 0));
        t.connect(port(s1, 2), port(s2, 1));
        a.sendTo(MacAddress::broadcast());
        QVERIFY(!t.sim().runUntilIdle(5 * kSec)); // storm never ends, but the call returns
        QVERIFY(int(t.sim().traceLog().size()) <= Simulator::kMaxTraceEntries);
    }
    void triangleStormIsBounded()
    {
        // Three switches in a ring multiply every broadcast; cables must cap the growth.
        Topology t;
        Switch *s1 = addSwitch(t), *s2 = addSwitch(t), *s3 = addSwitch(t);
        TestHost a{t};
        t.connect(a.nic(), port(s1, 0));
        t.connect(port(s1, 1), port(s2, 0));
        t.connect(port(s2, 1), port(s3, 0));
        t.connect(port(s3, 1), port(s1, 2));
        t.connect(port(s1, 3), port(s2, 2));
        t.connect(port(s2, 3), port(s3, 2));
        a.sendTo(MacAddress::broadcast());
        QVERIFY(!t.sim().runUntilIdle(2 * kSec));
        QVERIFY(hasDrop(t, "link congested"));
        for (const auto &l : t.links()) {
            QVERIFY(l->a->inFlight <= kMaxFramesInFlight);
            QVERIFY(l->b->inFlight <= kMaxFramesInFlight);
        }
    }
};

QTEST_APPLESS_MAIN(TestSwitching)
#include "tst_switching.moc"
