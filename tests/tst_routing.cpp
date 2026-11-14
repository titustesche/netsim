#include "testutil.h"

using namespace sim;
using namespace testutil;

class TestRouting : public QObject {
    Q_OBJECT
    struct OneRouter {
        Topology t;
        Pc *pc1, *pc2;
        Router *r;
        std::vector<Ipv4Packet> heard;
        OneRouter()
        {
            pc1 = addPc(t, "10.0.1.10", 24, "10.0.1.1");
            pc2 = addPc(t, "10.0.2.10", 24, "10.0.2.1");
            r = addRouter(t);
            configure(r, 0, "10.0.1.1", 24);
            configure(r, 1, "10.0.2.1", 24);
            t.connect(pc1->nic(), port(r, 0));
            t.connect(pc2->nic(), port(r, 1));
            pc1->ip().addListener([this](const Ipv4Packet &p) { heard.push_back(p); });
        }
    };
private slots:
    void routesBetweenSubnets()
    {
        OneRouter l;
        l.pc1->sendPacket(echoRequest("10.0.2.10"));
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(l.heard.size()), 1);
        QCOMPARE(l.heard[0].icmp.type, IcmpMessage::EchoReply);
        QCOMPARE(l.heard[0].ttl, 127);
        QCOMPARE(countTrace(l.t, TraceAction::Forwarded), 2);
    }
    void routerAnswersPing()
    {
        OneRouter l;
        l.pc1->sendPacket(echoRequest("10.0.1.1"));
        l.pc1->sendPacket(echoRequest("10.0.2.1", 128, 77, 2)); // far-side address
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(l.heard.size()), 2);
        QCOMPARE(l.heard[0].ttl, 255);
    }
    void interfacesDownByDefault()
    {
        Topology t;
        Router *r = addRouter(t);
        QCOMPARE(r->interfaces().size(), size_t(3));
        QCOMPARE(port(r, 0).name, QString("GigabitEthernet0/0"));
        QVERIFY(!port(r, 0).adminUp);
        QVERIFY(r->routingTable().empty());
    }
    void shutdownRemovesRoute()
    {
        OneRouter l;
        QCOMPARE(int(l.r->routingTable().size()), 2);
        l.r->setAdminUp(port(l.r, 1), false);
        QCOMPARE(int(l.r->routingTable().size()), 1);
        l.pc1->sendPacket(echoRequest("10.0.2.10"));
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(l.heard.size()), 1);
        QCOMPARE(l.heard[0].icmp.type, IcmpMessage::DestinationUnreachable);
        QCOMPARE(l.heard[0].src, ip("10.0.1.1"));
    }
    void threeRouters()
    {
        ThreeRouterLab l;
        std::vector<Ipv4Packet> heard;
        l.pc1->ip().addListener([&](const Ipv4Packet &p) { heard.push_back(p); });
        l.pc1->sendPacket(echoRequest("10.0.4.10"));
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(heard.size()), 1);
        QCOMPARE(heard[0].icmp.type, IcmpMessage::EchoReply);
        QCOMPARE(heard[0].ttl, 125);
    }
    void longestPrefixAndDefault()
    {
        Topology t;
        Router *r = addRouter(t);
        Router *a = addRouter(t);
        Router *b = addRouter(t);
        configure(r, 0, "192.168.1.1", 30);
        configure(r, 1, "192.168.2.1", 30);
        configure(a, 0, "192.168.1.2", 30);
        configure(b, 0, "192.168.2.2", 30);
        t.connect(port(r, 0), port(a, 0));
        t.connect(port(r, 1), port(b, 0));
        QVERIFY(r->addStaticRoute(Ipv4Network(ip("10.0.0.0"), 8), ip("192.168.1.2")).ok);
        QVERIFY(r->addStaticRoute(Ipv4Network(ip("10.1.0.0"), 16), ip("192.168.2.2")).ok);
        QCOMPARE(r->lookup(ip("10.1.2.3"))->nextHop, ip("192.168.2.2"));
        QCOMPARE(r->lookup(ip("10.2.2.3"))->nextHop, ip("192.168.1.2"));
        QVERIFY(!r->lookup(ip("8.8.8.8")));
        QVERIFY(r->addStaticRoute(Ipv4Network(ip("0.0.0.0"), 0), ip("192.168.2.2")).ok);
        QCOMPARE(r->lookup(ip("8.8.8.8"))->nextHop, ip("192.168.2.2"));
        QCOMPARE(r->lookup(ip("8.8.8.8"))->iface, &port(r, 1));
        QVERIFY(r->lookup(ip("192.168.1.2"))->connected);
        // duplicate is a no-op, removal works
        QVERIFY(r->addStaticRoute(Ipv4Network(ip("10.0.0.0"), 8), ip("192.168.1.2")).ok);
        QCOMPARE(int(r->staticRoutes().size()), 3);
        QVERIFY(r->removeStaticRoute(Ipv4Network(ip("10.0.0.0"), 8), ip("192.168.1.2")));
        QVERIFY(!r->removeStaticRoute(Ipv4Network(ip("10.0.0.0"), 8), ip("192.168.1.2")));
        QVERIFY(!r->addStaticRoute(Ipv4Network(ip("10.0.0.0"), 8), Ipv4Address()).ok);
    }
    void inactiveStaticRoute()
    {
        OneRouter l;
        l.r->addStaticRoute(Ipv4Network(ip("172.16.0.0"), 16), ip("9.9.9.9"));  // next hop unreachable
        l.r->addStaticRoute(Ipv4Network(ip("172.17.0.0"), 16), ip("10.0.1.1")); // next hop is ourselves
        QCOMPARE(int(l.r->routingTable().size()), 2);
        QVERIFY(!l.r->lookup(ip("172.16.1.1")));
        QVERIFY(!l.r->lookup(ip("172.17.1.1")));
    }
    void noRouteUnreachable()
    {
        OneRouter l;
        l.pc1->sendPacket(echoRequest("172.16.0.1"));
        QVERIFY(l.t.sim().runUntilIdle());
        QVERIFY(hasDrop(l.t, "no route to host"));
        QCOMPARE(int(l.heard.size()), 1);
        QCOMPARE(l.heard[0].icmp.type, IcmpMessage::DestinationUnreachable);
        QCOMPARE(l.heard[0].src, ip("10.0.1.1"));
        QCOMPARE(l.heard[0].icmp.origDst, ip("172.16.0.1"));
        QCOMPARE(l.heard[0].icmp.origId, quint16(77));
    }
    void routingLoopExpiresTtl()
    {
        Topology t;
        Pc *pc = addPc(t, "10.0.1.10", 24, "10.0.1.1");
        Router *a = addRouter(t);
        Router *b = addRouter(t);
        configure(a, 0, "10.0.1.1", 24);
        configure(a, 1, "10.0.2.1", 30);
        configure(b, 0, "10.0.2.2", 30);
        t.connect(pc->nic(), port(a, 0));
        t.connect(port(a, 1), port(b, 0));
        a->addStaticRoute(Ipv4Network(ip("0.0.0.0"), 0), ip("10.0.2.2"));
        b->addStaticRoute(Ipv4Network(ip("0.0.0.0"), 0), ip("10.0.2.1"));
        std::vector<Ipv4Packet> heard;
        pc->ip().addListener([&](const Ipv4Packet &p) { heard.push_back(p); });
        pc->sendPacket(echoRequest("99.99.99.99", 16));
        QVERIFY(t.sim().runUntilIdle());
        QVERIFY(hasDrop(t, "TTL expired"));
        QCOMPARE(int(heard.size()), 1);
        QCOMPARE(heard[0].icmp.type, IcmpMessage::TimeExceeded);
    }
    void overlapRejected()
    {
        OneRouter l;
        const Result r = l.r->setInterfaceAddress(port(l.r, 2), ip("10.0.1.129"), 25);
        QCOMPARE(r.error, QString("10.0.1.128/25 overlaps with GigabitEthernet0/0"));
        QVERIFY(!port(l.r, 2).hasAddress);
        // Re-addressing the same interface inside its own subnet is fine.
        QVERIFY(l.r->setInterfaceAddress(port(l.r, 0), ip("10.0.1.2"), 24).ok);
        QVERIFY(!l.r->setInterfaceAddress(port(l.r, 2), ip("10.0.9.0"), 24).ok);
    }
    void unaddressedInterfaceDropsTraffic()
    {
        OneRouter l;
        l.r->clearInterfaceAddress(port(l.r, 0));
        l.pc1->sendPacket(echoRequest("10.0.2.10"));
        QVERIFY(l.t.sim().runUntilIdle());
        QVERIFY(l.heard.empty());
    }
};

QTEST_APPLESS_MAIN(TestRouting)
#include "tst_routing.moc"
