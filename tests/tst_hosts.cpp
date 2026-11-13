#include "testutil.h"

using namespace sim;
using namespace testutil;

class TestHosts : public QObject {
    Q_OBJECT
    struct Lab {
        Topology t;
        Pc *pc1, *pc2;
        Switch *sw;
        std::vector<Ipv4Packet> heard;
        Lab()
        {
            pc1 = addPc(t, "10.0.0.1", 24);
            pc2 = addPc(t, "10.0.0.2", 24);
            sw = addSwitch(t);
            cable(t, pc1, sw);
            cable(t, pc2, sw);
            pc1->ip().addListener([this](const Ipv4Packet &p) { heard.push_back(p); });
        }
    };
private slots:
    void echo()
    {
        Lab l;
        l.pc1->sendPacket(echoRequest("10.0.0.2"));
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(l.heard.size()), 1);
        QCOMPARE(l.heard[0].icmp.type, IcmpMessage::EchoReply);
        QCOMPARE(l.heard[0].src, ip("10.0.0.2"));
        QCOMPARE(l.heard[0].ttl, 128);
        QCOMPARE(l.heard[0].icmp.id, quint16(77));

        // Order on the wire as seen from the two PCs: ARP request, ARP reply, echo, reply.
        QStringList sent;
        for (const TraceEntry &e : l.t.sim().traceLog()) {
            if (e.action == TraceAction::Sent)
                sent << summary(e.frame).section(' ', 0, 2);
        }
        QCOMPARE(sent, QStringList({"ARP Request who-has", "ARP Reply 10.0.0.2", "ICMP Echo Request", "ICMP Echo Reply"}));

        QCOMPARE(int(l.pc1->ip().arpTable().size()), 1);
        QCOMPARE(l.pc1->ip().arpTable()[0].ip, ip("10.0.0.2"));
        QCOMPARE(l.pc1->ip().arpTable()[0].mac, l.pc2->nic().mac);
        QCOMPARE(int(l.pc2->ip().arpTable().size()), 1);
    }
    void secondPingNeedsNoArp()
    {
        Lab l;
        l.pc1->sendPacket(echoRequest("10.0.0.2"));
        l.t.sim().runUntilIdle();
        l.t.sim().clearTrace();
        l.pc1->sendPacket(echoRequest("10.0.0.2", 128, 77, 2));
        l.t.sim().runUntilIdle();
        for (const TraceEntry &e : l.t.sim().traceLog())
            QVERIFY(!e.frame.isArp());
        QCOMPARE(int(l.heard.size()), 2);
    }
    void arpTimeout()
    {
        Lab l;
        l.pc1->sendPacket(echoRequest("10.0.0.9"));
        l.pc1->sendPacket(echoRequest("10.0.0.9", 128, 77, 2)); // shares the same ARP request
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(countTrace(l.t, TraceAction::Dropped, "ARP timeout"), 2);
        QCOMPARE(l.t.sim().now(), kArpTimeout);
        int requests = 0;
        for (const TraceEntry &e : l.t.sim().traceLog())
            requests += e.action == TraceAction::Sent && e.frame.isArp();
        QCOMPARE(requests, 1);
        QVERIFY(l.heard.empty());
    }
    void noGateway()
    {
        Lab l;
        l.pc1->sendPacket(echoRequest("8.8.8.8"));
        l.t.sim().runUntilIdle();
        QVERIFY(hasDrop(l.t, "no gateway"));
    }
    void noAddress()
    {
        Lab l;
        l.pc1->clearAddress();
        l.pc1->sendPacket(echoRequest("10.0.0.2"));
        l.t.sim().runUntilIdle();
        QVERIFY(hasDrop(l.t, "no IP address"));
    }
    void pingSelf()
    {
        Lab l;
        l.pc1->sendPacket(echoRequest("10.0.0.1"));
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(int(l.heard.size()), 1);
        QCOMPARE(countTrace(l.t, TraceAction::Sent), 0);
        QCOMPARE(l.t.sim().now(), Time(0));
    }
    void invalidAddressKeepsOld()
    {
        Lab l;
        QVERIFY(!l.pc1->setAddress(ip("10.0.0.0"), 24).ok);
        QVERIFY(!l.pc1->setAddress(ip("10.0.0.255"), 24).ok);
        QCOMPARE(l.pc1->nic().address, ip("10.0.0.1"));
        QVERIFY(!l.pc1->setGateway(ip("127.0.0.1")).ok);
        QVERIFY(!l.pc1->hasGateway);
        QVERIFY(l.pc1->setGateway(ip("10.0.0.254")).ok);
        QVERIFY(l.pc1->setGateway(std::nullopt).ok);
        QVERIFY(!l.pc1->hasGateway);
    }
    void readdressingForgetsNeighbours()
    {
        Lab l;
        l.pc1->sendPacket(echoRequest("10.0.0.2"));
        l.t.sim().runUntilIdle();
        QVERIFY(l.pc1->setAddress(ip("10.0.0.7"), 24).ok);
        QVERIFY(l.pc1->ip().arpTable().empty());
    }
    void unplugMidExchange()
    {
        Lab l;
        l.pc1->sendPacket(echoRequest("10.0.0.2"));
        l.t.sim().runUntil(kLinkDelay);
        l.t.removeLink(l.pc2->nic().link->id);
        QVERIFY(l.t.sim().runUntilIdle());
        QVERIFY(l.heard.empty());
    }
};

QTEST_APPLESS_MAIN(TestHosts)
#include "tst_hosts.moc"
