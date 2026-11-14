#include "testutil.h"

#include "cli/iossession.h"
#include "cli/pcshell.h"
#include "core/catalog.h"
#include "core/multilayerswitch.h"
#include "core/serializer.h"

#include <QJsonArray>
#include <QJsonDocument>

using namespace sim;
using namespace testutil;

static Pc *addClient(Topology &t)
{
    Pc *pc = addPc(t, nullptr, 0);
    pc->setDhcpEnabled(true);
    return pc;
}
static int pings(Topology &t, Device *from, const char *target, int count = 4)
{
    PingProcess ping(ipHostOf(*from), ip(target), count);
    int received = -1;
    ping.onFinished = [&](int, int r, Time, Time, Time) { received = r; };
    ping.start();
    t.sim().runUntilIdle();
    return received;
}
static QString address(const Pc *pc)
{
    return pc->nic().hasAddress ? QString("%1/%2").arg(pc->nic().address.toString()).arg(pc->nic().prefix) : QString();
}
static void addPool(DhcpServer &server, const char *name, const char *network, int prefix, const char *router = nullptr)
{
    server.addPool(name);
    QVERIFY(server.setPoolNetwork(name, Ipv4Network(ip(network), prefix)).ok);
    if (router)
        QVERIFY(server.setPoolRouter(name, ip(router)).ok);
}
struct Console {
    QString text;
    void attach(TerminalSession &s) { s.onOutput = [this](const QString &t) { text += t; }; }
    QString take()
    {
        QString t = text;
        text.clear();
        return t;
    }
};
template <class Session> static void run(Session &s, std::initializer_list<const char *> lines)
{
    for (const char *line : lines)
        s.execute(line);
}

// Two DHCP clients on a switch behind router port 0 (10.0.0.1/24). No pool yet.
struct Lan {
    Topology t;
    Router *r;
    Switch *sw;
    Pc *a, *b;
    Lan()
    {
        r = addRouter(t);
        sw = addSwitch(t);
        configure(r, 0, "10.0.0.1", 24);
        t.connect(port(r, 0), port(sw, 23));
        a = addClient(t);
        b = addClient(t);
        t.connect(a->nic(), port(sw, 0));
        t.connect(b->nic(), port(sw, 1));
    }
};

class TestDhcp : public QObject {
    Q_OBJECT
private slots:
    void routerHandsOutAddresses()
    {
        Lan l;
        addPool(l.r->dhcpServer(), "LAN", "10.0.0.0", 24, "10.0.0.1");
        QVERIFY(l.r->dhcpServer().setPoolDns("LAN", ip("10.0.0.53")).ok);
        l.t.sim().runUntilIdle();
        // The router's own address is never handed out.
        QCOMPARE(address(l.a), QString("10.0.0.2/24"));
        QCOMPARE(address(l.b), QString("10.0.0.3/24"));
        QCOMPARE(l.a->dhcp().state(), DhcpClient::Bound);
        QVERIFY(l.a->hasGateway);
        QCOMPARE(l.a->gateway, ip("10.0.0.1"));
        QCOMPARE(l.a->dhcp().server(), ip("10.0.0.1"));
        QCOMPARE(l.a->dhcp().dnsServer(), ip("10.0.0.53"));
        QCOMPARE(int(l.r->dhcpServer().bindings().size()), 2);
        QCOMPARE(pings(l.t, l.a, "10.0.0.3"), 4);
        QCOMPARE(pings(l.t, l.a, "10.0.0.1"), 4);
        // Discover, Offer, Request, Ack all show up in the trace.
        QSet<int> seen;
        for (const TraceEntry &e : l.t.sim().traceLog()) {
            if (e.frame.ip() && e.frame.ip()->dhcp)
                seen.insert(e.frame.ip()->dhcp->type);
        }
        QVERIFY(seen.contains(DhcpMessage::Discover) && seen.contains(DhcpMessage::Offer)
                && seen.contains(DhcpMessage::Request) && seen.contains(DhcpMessage::Ack));
    }
    void staticAddressRefusedWhileDhcp()
    {
        Topology t;
        Pc *pc = addPc(t, "10.0.0.5", 24, "10.0.0.1");
        pc->setDhcpEnabled(true);
        QVERIFY(!pc->nic().hasAddress); // the static address is dropped
        QVERIFY(!pc->hasGateway);
        QVERIFY(!pc->setAddress(ip("10.0.0.5"), 24).ok);
        pc->setDhcpEnabled(false);
        QVERIFY(pc->setAddress(ip("10.0.0.5"), 24).ok);
    }
    void excludedAddressesAreSkipped()
    {
        Lan l;
        QVERIFY(l.r->dhcpServer().addExcluded(ip("10.0.0.1"), ip("10.0.0.99")).ok);
        QVERIFY(l.r->dhcpServer().addExcluded(ip("10.0.0.101"), ip("10.0.0.101")).ok);
        QVERIFY(!l.r->dhcpServer().addExcluded(ip("10.0.0.9"), ip("10.0.0.1")).ok);
        addPool(l.r->dhcpServer(), "LAN", "10.0.0.0", 24);
        l.t.sim().runUntilIdle();
        QCOMPARE(address(l.a), QString("10.0.0.100/24"));
        QCOMPARE(address(l.b), QString("10.0.0.102/24"));
        QVERIFY(!l.a->hasGateway); // the pool names no default router
    }
    void withoutServerClientsTakeLinkLocalAddress()
    {
        Lan l;
        l.t.sim().runUntilIdle();
        QCOMPARE(l.a->dhcp().state(), DhcpClient::Failed);
        QVERIFY(address(l.a).startsWith("169.254."));
        QVERIFY(address(l.a).endsWith("/16"));
        QVERIFY(address(l.a) != address(l.b));
        QVERIFY(l.t.sim().now() >= DhcpClient::kAttempts * DhcpClient::kTimeout);
        // Configuring the server makes them try again.
        addPool(l.r->dhcpServer(), "LAN", "10.0.0.0", 24, "10.0.0.1");
        l.t.sim().runUntilIdle();
        QCOMPARE(l.a->dhcp().state(), DhcpClient::Bound);
        QVERIFY(address(l.a).startsWith("10.0.0."));
        QVERIFY(address(l.b).startsWith("10.0.0."));
    }
    void poolRunsOut()
    {
        Lan l;
        addPool(l.r->dhcpServer(), "TINY", "10.0.0.0", 30, "10.0.0.1"); // hosts .1 (router) and .2
        l.t.sim().runUntilIdle();
        const QStringList got{address(l.a), address(l.b)};
        QCOMPARE(got.count("10.0.0.2/30"), 1);
        QCOMPARE(int(got.filter("169.254.").size()), 1);
    }
    void releaseAndRenew()
    {
        Lan l;
        addPool(l.r->dhcpServer(), "LAN", "10.0.0.0", 24, "10.0.0.1");
        l.t.sim().runUntilIdle();
        QCOMPARE(address(l.a), QString("10.0.0.2/24"));
        l.a->releaseDhcp();
        l.t.sim().runUntilIdle();
        QCOMPARE(address(l.a), QString());
        QVERIFY(!l.a->hasGateway);
        QCOMPARE(l.a->dhcp().state(), DhcpClient::Idle);
        QCOMPARE(int(l.r->dhcpServer().bindings().size()), 1); // the server was told
        l.a->renewDhcp();
        l.t.sim().runUntilIdle();
        QCOMPARE(address(l.a), QString("10.0.0.2/24"));
        // Renewing a bound client keeps its address.
        l.b->renewDhcp();
        l.t.sim().runUntilIdle();
        QCOMPARE(address(l.b), QString("10.0.0.3/24"));
        QCOMPARE(int(l.r->dhcpServer().bindings().size()), 2);
    }
    void unpluggingLosesTheLease()
    {
        Lan l;
        addPool(l.r->dhcpServer(), "LAN", "10.0.0.0", 24, "10.0.0.1");
        l.t.sim().runUntilIdle();
        QVERIFY(l.a->nic().hasAddress);
        l.t.removeLink(l.a->nic().link->id);
        QVERIFY(!l.a->nic().hasAddress);
        l.t.connect(l.a->nic(), port(l.sw, 5));
        l.t.sim().runUntilIdle();
        QCOMPARE(address(l.a), QString("10.0.0.2/24")); // the server remembers the computer
    }
    void changingThePoolNetworkForgetsLeases()
    {
        Lan l;
        addPool(l.r->dhcpServer(), "LAN", "10.0.0.0", 24, "10.0.0.1");
        l.t.sim().runUntilIdle();
        QVERIFY(l.r->dhcpServer().setPoolNetwork("LAN", Ipv4Network(ip("10.0.0.0"), 25)).ok);
        QVERIFY(l.r->dhcpServer().bindings().empty());
        QVERIFY(!l.r->dhcpServer().setPoolNetwork("LAN", Ipv4Network(ip("10.0.0.0"), 31)).ok);
        l.r->dhcpServer().addPool("OTHER");
        QVERIFY(!l.r->dhcpServer().setPoolNetwork("OTHER", Ipv4Network(ip("10.0.0.0"), 24)).ok); // overlaps
        QVERIFY(l.r->dhcpServer().removePool("other"));
        QVERIFY(!l.r->dhcpServer().removePool("other"));
    }
    void serverDeviceHandsOutAddresses()
    {
        Topology t;
        Switch *sw = addSwitch(t);
        Pc *server = static_cast<Pc *>(t.addDevice(*findModel("Server-PT")));
        QVERIFY(server->dhcpServer());
        QVERIFY(server->setAddress(ip("192.168.1.10"), 24).ok);
        addPool(*server->dhcpServer(), "serverPool", "192.168.1.0", 24, "192.168.1.1");
        Pc *a = addClient(t);
        QVERIFY(!a->dhcpServer()); // an ordinary computer is no server
        t.connect(server->nic(), port(sw, 0));
        t.connect(a->nic(), port(sw, 1));
        t.sim().runUntilIdle();
        QCOMPARE(address(a), QString("192.168.1.1/24").replace(".1/", ".2/")); // .1 is the gateway
        QCOMPARE(a->gateway, ip("192.168.1.1"));
        QCOMPARE(a->dhcp().server(), ip("192.168.1.10"));
        QCOMPARE(pings(t, a, "192.168.1.10"), 4);
    }
    void relayAgentReachesRemoteServer()
    {
        // client - sw - R1 (relay) - R2 (server for the client's network)
        Topology t;
        Router *r1 = addRouter(t), *r2 = addRouter(t);
        Switch *sw = addSwitch(t);
        Pc *a = addClient(t);
        configure(r1, 0, "10.0.1.1", 24);
        configure(r1, 1, "10.0.2.1", 24);
        configure(r2, 0, "10.0.2.2", 24);
        t.connect(a->nic(), port(sw, 0));
        t.connect(port(sw, 23), port(r1, 0));
        t.connect(port(r1, 1), port(r2, 0));
        QVERIFY(r2->addStaticRoute(Ipv4Network(ip("10.0.1.0"), 24), ip("10.0.2.1")).ok);
        addPool(r2->dhcpServer(), "REMOTE", "10.0.1.0", 24, "10.0.1.1");
        addPool(r2->dhcpServer(), "LOCAL", "10.0.2.0", 24, "10.0.2.2");
        t.sim().runUntilIdle();
        QVERIFY(address(a).startsWith("169.254.")); // broadcasts do not cross the router
        r1->setHelperAddress(port(r1, 0), ip("10.0.2.2"));
        t.sim().runUntilIdle();
        QCOMPARE(address(a), QString("10.0.1.2/24")); // from the pool of the relay's network
        QCOMPARE(a->gateway, ip("10.0.1.1"));
        QCOMPARE(a->dhcp().server(), ip("10.0.2.2"));
        QCOMPARE(pings(t, a, "10.0.2.2"), 4);
        // The Release is routed to the server.
        a->releaseDhcp();
        t.sim().runUntilIdle();
        QVERIFY(r2->dhcpServer().bindings().empty());
        r1->setHelperAddress(port(r1, 0), std::nullopt);
        QVERIFY(!port(r1, 0).hasHelper);
    }
    void layer3SwitchServesEachVlan()
    {
        Topology t;
        auto *mls = static_cast<MultilayerSwitch *>(t.addDevice(DeviceKind::MultilayerSwitch));
        QVERIFY(mls->setIpRouting(true).ok);
        Pc *a = addClient(t), *b = addClient(t);
        t.connect(a->nic(), port(mls, 0));
        t.connect(b->nic(), port(mls, 1));
        QVERIFY(mls->setAccessVlan(port(mls, 0), 10).ok);
        QVERIFY(mls->setAccessVlan(port(mls, 1), 20).ok);
        for (int vlan : {10, 20}) {
            Interface *svi = nullptr;
            QVERIFY(mls->createVlanInterface(vlan, &svi).ok);
            QVERIFY(mls->setInterfaceAddress(*svi, Ipv4Address((10u << 24) | (quint32(vlan) << 8) | 1), 24).ok);
        }
        addPool(mls->dhcpServer(), "V10", "10.0.10.0", 24, "10.0.10.1");
        addPool(mls->dhcpServer(), "V20", "10.0.20.0", 24, "10.0.20.1");
        t.sim().runUntilIdle();
        QCOMPARE(address(a), QString("10.0.10.2/24"));
        QCOMPARE(address(b), QString("10.0.20.2/24"));
        QCOMPARE(pings(t, a, "10.0.20.2"), 4); // routed between the VLANs
    }
    void iosConfiguresServerAndRelay()
    {
        Lan l;
        IosSession ios(*l.r);
        Console c;
        c.attach(ios);
        run(ios, {"enable", "configure terminal", "ip dhcp excluded-address 10.0.0.1 10.0.0.9", "ip dhcp excluded-address 10.0.0.11",
                  "ip dhcp pool LAN"});
        QCOMPARE(ios.prompt(), l.r->hostname + "(dhcp-config)#");
        run(ios, {"network 10.0.0.0 255.255.255.0", "default-router 10.0.0.1", "dns-server 10.0.0.53"});
        QCOMPARE(c.take(), QString("Enter configuration commands, one per line.  End with CNTL/Z.\n"));
        ios.execute("network 10.0.0.0 255.0.255.0");
        QCOMPARE(c.take(), QString("% Bad mask\n"));
        // A global command leaves pool mode, as on IOS.
        ios.execute("interface g0/1");
        QCOMPARE(ios.prompt(), l.r->hostname + "(config-if)#");
        run(ios, {"ip helper-address 192.168.9.9", "end"});
        QCOMPARE(c.take(), QString());
        QVERIFY(port(l.r, 1).hasHelper);
        QCOMPARE(port(l.r, 1).helperAddress, ip("192.168.9.9"));

        l.t.sim().runUntilIdle();
        QCOMPARE(address(l.a), QString("10.0.0.10/24"));
        QCOMPARE(address(l.b), QString("10.0.0.12/24"));
        QCOMPARE(l.a->dhcp().dnsServer(), ip("10.0.0.53"));

        ios.execute("show ip dhcp binding");
        const QString bindings = c.take();
        QVERIFY2(bindings.contains(QString("10.0.0.10        %1").arg(l.a->nic().mac.toCiscoString())), qPrintable(bindings));
        QVERIFY(bindings.contains("10.0.0.12 "));
        ios.execute("show ip dhcp pool");
        const QString pool = c.take();
        QVERIFY2(pool.contains("Pool LAN :"), qPrintable(pool));
        QVERIFY(pool.contains("Total addresses                : 254\n"));
        QVERIFY(pool.contains("Leased addresses               : 2\n"));
        ios.execute("show running-config");
        const QString config = c.take();
        QVERIFY2(config.contains("ip dhcp excluded-address 10.0.0.1 10.0.0.9\nip dhcp excluded-address 10.0.0.11\n!\n"
                                 "ip dhcp pool LAN\n network 10.0.0.0 255.255.255.0\n default-router 10.0.0.1\n dns-server 10.0.0.53\n!\n"),
                 qPrintable(config));
        QVERIFY(config.contains(" ip helper-address 192.168.9.9\n"));

        ios.execute("clear ip dhcp binding *");
        QVERIFY(l.r->dhcpServer().bindings().empty());
        run(ios, {"configure terminal", "no ip dhcp excluded-address 10.0.0.11", "ip dhcp pool LAN", "no default-router", "no dns-server",
                  "exit", "interface g0/1", "no ip helper-address", "exit"});
        QCOMPARE(int(l.r->dhcpServer().excluded().size()), 1);
        QVERIFY(l.r->dhcpServer().pool("LAN")->defaultRouter.isNull());
        QVERIFY(!port(l.r, 1).hasHelper);
        c.take();
        ios.execute("no ip dhcp excluded-address 10.0.0.11");
        QCOMPARE(c.take(), QString("% Range is not in the database.\n"));
        ios.execute("no ip dhcp pool LAN");
        QVERIFY(l.r->dhcpServer().pools().empty());
        ios.execute("no ip dhcp pool LAN");
        QCOMPARE(c.take(), QString("% LAN is not in the database.\n"));
    }
    void pcShellRenewsAndReleases()
    {
        Lan l;
        addPool(l.r->dhcpServer(), "LAN", "10.0.0.0", 24, "10.0.0.1");
        QVERIFY(l.r->dhcpServer().setPoolDns("LAN", ip("10.0.0.53")).ok);
        l.t.sim().runUntilIdle();
        PcShell shell(*l.a);
        Console c;
        c.attach(shell);
        shell.execute("ipconfig /all");
        QString out = c.take();
        QVERIFY2(out.contains("DHCP Enabled. . . . . . . . . . : Yes\n"), qPrintable(out));
        QVERIFY(out.contains("IPv4 Address. . . . . . . . . . : 10.0.0.2\n"));
        QVERIFY(out.contains("DHCP Server . . . . . . . . . . : 10.0.0.1\n"));
        QVERIFY(out.contains("DNS Servers . . . . . . . . . . : 10.0.0.53\n"));
        shell.execute("ipconfig /release");
        QVERIFY(shell.busy());
        l.t.sim().runUntilIdle();
        QVERIFY(!shell.busy());
        QVERIFY(c.take().contains("IPv4 Address. . . . . . . . . . : \n"));
        QCOMPARE(int(l.r->dhcpServer().bindings().size()), 1);
        shell.execute("ipconfig /renew");
        QVERIFY(shell.busy());
        l.t.sim().runUntilIdle();
        QVERIFY(!shell.busy());
        QVERIFY(c.take().contains("IPv4 Address. . . . . . . . . . : 10.0.0.2\n"));

        // No server: the renewal times out and the PC configures itself.
        l.r->dhcpServer().removePool("LAN");
        shell.execute("ipconfig /renew");
        l.t.sim().runUntilIdle();
        out = c.take();
        QVERIFY2(out.contains("unable to contact your DHCP server"), qPrintable(out));
        QVERIFY(out.contains("Autoconfiguration IPv4 Address. : 169.254."));
        QVERIFY(!shell.busy());

        // A PC with a static address has nothing to renew.
        Pc *fixed = addPc(l.t, "10.0.0.200", 24);
        PcShell other(*fixed);
        c.attach(other);
        other.execute("ipconfig /renew");
        QVERIFY(c.take().startsWith("The operation failed"));
        other.execute("ipconfig /all");
        QVERIFY(c.take().contains("DHCP Enabled. . . . . . . . . . : No\n"));
        other.execute("ipconfig /bogus");
        QCOMPARE(c.take(), QString("Usage: ipconfig [/all | /release | /renew]\n"));
    }
    void savedAndLoaded()
    {
        Lan l;
        addPool(l.r->dhcpServer(), "LAN", "10.0.0.0", 24, "10.0.0.1");
        QVERIFY(l.r->dhcpServer().setPoolDns("LAN", ip("10.0.0.53")).ok);
        l.r->dhcpServer().addPool("EMPTY");
        QVERIFY(l.r->dhcpServer().addExcluded(ip("10.0.0.1"), ip("10.0.0.9")).ok);
        l.r->setHelperAddress(port(l.r, 1), ip("172.16.0.1"));
        Pc *server = static_cast<Pc *>(l.t.addDevice(*findModel("Server-PT")));
        addPool(*server->dhcpServer(), "S", "192.168.1.0", 24);
        l.t.sim().runUntilIdle();
        QCOMPARE(address(l.a), QString("10.0.0.10/24"));

        const QJsonObject json = toJson(l.t);
        // The leased address is not part of the file.
        const QByteArray text = QJsonDocument(json).toJson();
        QVERIFY(!text.contains("10.0.0.10"));

        Topology t;
        QVERIFY(fromJson(json, t).ok);
        Router *r = static_cast<Router *>(t.device(l.r->id()));
        Pc *a = static_cast<Pc *>(t.device(l.a->id()));
        QCOMPARE(int(r->dhcpServer().pools().size()), 2);
        const DhcpPool *pool = r->dhcpServer().pool("LAN");
        QVERIFY(pool && pool->hasNetwork);
        QCOMPARE(pool->network, Ipv4Network(ip("10.0.0.0"), 24));
        QCOMPARE(pool->defaultRouter, ip("10.0.0.1"));
        QCOMPARE(pool->dnsServer, ip("10.0.0.53"));
        QVERIFY(!r->dhcpServer().pool("EMPTY")->hasNetwork);
        QCOMPARE(int(r->dhcpServer().excluded().size()), 1);
        QCOMPARE(port(r, 1).helperAddress, ip("172.16.0.1"));
        QVERIFY(port(r, 1).hasHelper);
        QCOMPARE(int(static_cast<Pc *>(t.device(server->id()))->dhcpServer()->pools().size()), 1);
        QVERIFY(a->dhcpEnabled());
        t.sim().runUntilIdle();
        QCOMPARE(address(a), QString("10.0.0.10/24")); // asked again after loading
        QCOMPARE(toJson(t), json);

        // A pool on a device that cannot be a server is rejected.
        QJsonObject bad = json;
        QJsonArray devices = bad["devices"].toArray();
        for (int i = 0; i < devices.size(); ++i) {
            QJsonObject d = devices[i].toObject();
            if (d["id"].toInt() == l.a->id()) {
                d["dhcp"] = QJsonObject{{"pools", QJsonArray{QJsonObject{{"name", "X"}}}}};
                devices[i] = d;
            }
        }
        bad["devices"] = devices;
        Topology untouched;
        QVERIFY(!fromJson(bad, untouched).ok);
    }
};

QTEST_APPLESS_MAIN(TestDhcp)
#include "tst_dhcp.moc"
