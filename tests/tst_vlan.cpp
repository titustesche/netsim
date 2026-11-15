#include "testutil.h"

#include "cli/iossession.h"
#include "core/multilayerswitch.h"
#include "core/serializer.h"

#include <QJsonArray>
#include <QJsonDocument>

using namespace sim;
using namespace testutil;

// Hints, without the "gateway not found" ones: most fixtures here have no router yet.
static QStringList messages(const Topology &t)
{
    QStringList out;
    for (const Diagnostic &d : t.diagnostics()) {
        if (!d.message.startsWith("Gateway "))
            out << d.message;
    }
    return out;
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
static Interface &named(Device *d, const char *name)
{
    Interface *i = d->interface(name);
    Q_ASSERT(i);
    return *i;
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
static void run(IosSession &s, std::initializer_list<const char *> lines)
{
    for (const char *line : lines)
        s.execute(line);
}

// Two switches joined by a trunk; VLAN 10 and VLAN 20 computers on each.
struct TwoSwitches {
    Topology t;
    Switch *s1, *s2;
    Pc *a10, *a20, *b10, *b20;
    TwoSwitches()
    {
        s1 = addSwitch(t);
        s2 = addSwitch(t);
        a10 = addPc(t, "10.0.10.1", 24, "10.0.10.254");
        a20 = addPc(t, "10.0.20.1", 24, "10.0.20.254");
        b10 = addPc(t, "10.0.10.2", 24, "10.0.10.254");
        b20 = addPc(t, "10.0.20.2", 24, "10.0.20.254");
        t.connect(a10->nic(), port(s1, 0));
        t.connect(a20->nic(), port(s1, 1));
        t.connect(b10->nic(), port(s2, 0));
        t.connect(b20->nic(), port(s2, 1));
        t.connect(port(s1, 23), port(s2, 23));
        for (Switch *sw : {s1, s2}) {
            QVERIFY(sw->setAccessVlan(port(sw, 0), 10).ok);
            QVERIFY(sw->setAccessVlan(port(sw, 1), 20).ok);
            sw->setTrunk(port(sw, 23), true);
        }
    }
};

class TestVlan : public QObject {
    Q_OBJECT
private slots:
    void accessVlansIsolate()
    {
        Topology t;
        Switch *sw = addSwitch(t);
        Pc *a = addPc(t, "10.0.0.1", 24), *b = addPc(t, "10.0.0.2", 24), *c = addPc(t, "10.0.0.3", 24);
        t.connect(a->nic(), port(sw, 0));
        t.connect(b->nic(), port(sw, 1));
        t.connect(c->nic(), port(sw, 2));
        QCOMPARE(pings(t, a, "10.0.0.2"), 4); // everything starts in VLAN 1
        QVERIFY(sw->setAccessVlan(port(sw, 0), 10).ok);
        QVERIFY(sw->vlans().contains(10));    // created on demand, as IOS does
        QCOMPARE(sw->vlans().value(10), QString("VLAN0010"));
        QCOMPARE(pings(t, a, "10.0.0.2"), 0); // same subnet, different VLAN
        QCOMPARE(pings(t, b, "10.0.0.3"), 4);
        QVERIFY(sw->setAccessVlan(port(sw, 1), 10).ok);
        QCOMPARE(pings(t, a, "10.0.0.2"), 4);
        // The MAC table is per VLAN.
        for (const auto &entry : sw->macTable())
            QCOMPARE(entry.vlan, entry.port == &port(sw, 2) ? 1 : 10);
        QVERIFY(!sw->setAccessVlan(port(sw, 0), 0).ok);
        QVERIFY(!sw->setAccessVlan(port(sw, 0), 4095).ok);
    }
    void trunkCarriesTaggedVlans()
    {
        TwoSwitches l;
        QCOMPARE(pings(l.t, l.a10, "10.0.10.2"), 4);
        QCOMPARE(pings(l.t, l.a20, "10.0.20.2"), 4);
        bool taggedOnTrunk = false;
        for (const TraceEntry &e : l.t.sim().traceLog()) {
            const bool trunk = e.deviceId == l.s1->id() && e.interfaceName == port(l.s1, 23).name;
            if (trunk && e.action != TraceAction::Received)
                taggedOnTrunk = taggedOnTrunk || (e.frame.vlan && (*e.frame.vlan == 10 || *e.frame.vlan == 20));
            if (!trunk && e.deviceId == l.s1->id() && e.action != TraceAction::Received)
                QVERIFY2(!e.frame.vlan, "access ports send untagged frames");
        }
        QVERIFY(taggedOnTrunk);
        // Computers never see a tag.
        QVERIFY(!hasDrop(l.t, "unexpected VLAN tag"));
        QCOMPARE(messages(l.t), QStringList());
    }
    void nativeVlanIsUntagged()
    {
        TwoSwitches l;
        for (Switch *sw : {l.s1, l.s2})
            QVERIFY(sw->setNativeVlan(port(sw, 23), 10).ok);
        l.t.sim().clearTrace();
        QCOMPARE(pings(l.t, l.a10, "10.0.10.2"), 4);
        for (const TraceEntry &e : l.t.sim().traceLog()) {
            if (e.interfaceName == port(l.s1, 23).name && e.deviceId == l.s1->id() && e.action != TraceAction::Received)
                QVERIFY(!e.frame.vlan);
        }
        QCOMPARE(pings(l.t, l.a20, "10.0.20.2"), 4);
        // Mismatch: VLAN 10 leaves s1 untagged and arrives in s2's native VLAN 1.
        QVERIFY(l.s2->setNativeVlan(port(l.s2, 23), 1).ok);
        QCOMPARE(pings(l.t, l.a10, "10.0.10.2"), 0);
        QVERIFY(messages(l.t).join('|').contains("Native VLAN mismatch: FastEthernet0/24 uses 10, Switch2 FastEthernet0/24 uses 1"));
    }
    void vlanMustExistAndBeAllowed()
    {
        TwoSwitches l;
        QVERIFY(l.s2->removeVlan(10).ok);
        QCOMPARE(pings(l.t, l.a10, "10.0.10.2"), 0);
        QVERIFY(hasDrop(l.t, "VLAN 10 does not exist on this switch"));
        QVERIFY(messages(l.t).contains("VLAN 10 is assigned to FastEthernet0/1 but does not exist on this switch"));
        QVERIFY(!l.s2->removeVlan(1).ok);
        QVERIFY(!l.s2->removeVlan(999).ok);
        QVERIFY(l.s2->createVlan(10, "Sales").ok);
        QCOMPARE(l.s2->vlans().value(10), QString("Sales"));
        QCOMPARE(pings(l.t, l.a10, "10.0.10.2"), 4);

        l.s1->setAllowedVlans(port(l.s1, 23), {20});
        l.t.sim().clearTrace();
        QCOMPARE(pings(l.t, l.a10, "10.0.10.2"), 0);
        QCOMPARE(pings(l.t, l.a20, "10.0.20.2"), 4);
        l.s1->setAllowedVlans(port(l.s1, 23), {});
        QCOMPARE(pings(l.t, l.a10, "10.0.10.2"), 4);
    }
    void trunkToAccessMismatch()
    {
        TwoSwitches l;
        l.s2->setTrunk(port(l.s2, 23), false); // access port in VLAN 1 facing a trunk
        l.t.sim().clearTrace();
        QCOMPARE(pings(l.t, l.a10, "10.0.10.2"), 0);
        QVERIFY(hasDrop(l.t, "VLAN-tagged frame on an access port"));
        QVERIFY(messages(l.t).contains("FastEthernet0/24 is a trunk but Switch2 FastEthernet0/24 at the other end is an access port"));
        // A computer plugged into a trunk port sees tags it cannot use.
        Pc *pc = addPc(l.t, "10.0.10.9", 24);
        l.t.connect(pc->nic(), port(l.s1, 5));
        l.s1->setTrunk(port(l.s1, 5), true);
        l.t.sim().clearTrace();
        pings(l.t, l.a10, "10.0.10.9");
        QVERIFY(hasDrop(l.t, "unexpected VLAN tag"));
    }
    void routerOnAStick()
    {
        TwoSwitches l;
        Router *r = addRouter(l.t);
        Interface &trunk = port(r, 0);
        l.t.connect(trunk, port(l.s1, 22));
        r->setAdminUp(trunk, true);
        Interface *sub10 = nullptr, *sub20 = nullptr;
        QVERIFY(r->addSubinterface(trunk, 10, &sub10).ok);
        QVERIFY(r->addSubinterface(trunk, 20, &sub20).ok);
        QCOMPARE(sub10->name, QString("GigabitEthernet0/0.10"));
        QCOMPARE(sub10->mac, trunk.mac);
        // Order: the port, its subinterfaces, then the next port.
        QCOMPARE(r->interfaces()[1].get(), sub10);
        QCOMPARE(r->interfaces()[2].get(), sub20);
        QCOMPARE(r->interfaces()[3]->name, QString("GigabitEthernet0/1"));
        QCOMPARE(r->setInterfaceAddress(*sub10, ip("10.0.10.254"), 24).error,
                 QString("Configure the VLAN of this subinterface first (encapsulation dot1Q)"));
        QVERIFY(r->setEncapsulation(*sub10, 10).ok);
        QVERIFY(r->setEncapsulation(*sub20, 20).ok);
        QCOMPARE(r->setEncapsulation(*sub20, 10).error, QString("VLAN 10 is already used by GigabitEthernet0/0.10"));
        QVERIFY(r->setInterfaceAddress(*sub10, ip("10.0.10.254"), 24).ok);
        QVERIFY(r->setInterfaceAddress(*sub20, ip("10.0.20.254"), 24).ok);
        QVERIFY(sub10->isUp());

        // The switch port towards the router must be a trunk.
        QCOMPARE(pings(l.t, l.a10, "10.0.20.2"), 0);
        QVERIFY(messages(l.t).contains("FastEthernet0/23 must be a trunk: Router1 GigabitEthernet0/0 uses VLAN subinterfaces"));
        l.s1->setTrunk(port(l.s1, 22), true);
        QVERIFY(l.t.diagnostics().empty()); // every PC finds its gateway on a subinterface, through the trunks
        QCOMPARE(pings(l.t, l.a10, "10.0.20.2"), 4); // routed between VLANs, across the trunk to s2
        QCOMPARE(pings(l.t, l.b20, "10.0.10.1"), 4);
        QCOMPARE(pings(l.t, l.a10, "10.0.10.254"), 4);
        QCOMPARE(int(r->routingTable().size()), 2);
        QCOMPARE(r->routingTable()[0].iface, sub10);

        // Shutting the port takes its subinterfaces down with it.
        r->setAdminUp(trunk, false);
        QVERIFY(!sub10->isUp());
        QVERIFY(r->routingTable().empty());
        r->setAdminUp(trunk, true);
        r->setAdminUp(*sub20, false);
        QCOMPARE(pings(l.t, l.a10, "10.0.20.2"), 0);
        r->setAdminUp(*sub20, true);
        r->removeSubinterface(*sub20);
        QCOMPARE(r->interfaces()[2]->name, QString("GigabitEthernet0/1"));
        QVERIFY(!r->addSubinterface(*sub10, 5).ok); // no subinterface of a subinterface
        QVERIFY(!r->addSubinterface(trunk, 0).ok);
        // Cables go to physical ports only.
        QVERIFY(!l.t.connect(*sub10, port(l.s1, 9)).ok);
        QVERIFY(l.t.freePortPair(*r, *l.s1, std::nullopt)->first->name == "GigabitEthernet0/1");
    }
    void layer3SwitchRoutesBetweenVlans()
    {
        Topology t;
        auto *mls = static_cast<MultilayerSwitch *>(t.addDevice(*findModel("3560-24PS")));
        Pc *a = addPc(t, "10.0.10.1", 24, "10.0.10.254");
        Pc *b = addPc(t, "10.0.20.1", 24, "10.0.20.254");
        t.connect(a->nic(), port(mls, 0));
        t.connect(b->nic(), port(mls, 1));
        mls->setAccessVlan(port(mls, 0), 10);
        mls->setAccessVlan(port(mls, 1), 20);
        Interface *v10 = nullptr, *v20 = nullptr;
        QVERIFY(mls->createVlanInterface(10, &v10).ok);
        QVERIFY(mls->createVlanInterface(20, &v20).ok);
        QCOMPARE(v10->name, QString("Vlan10"));
        QVERIFY(v10->adminUp);
        QVERIFY(v10->mac != v20->mac);
        QVERIFY(mls->setInterfaceAddress(*v10, ip("10.0.10.254"), 24).ok);
        QVERIFY(mls->setInterfaceAddress(*v20, ip("10.0.20.254"), 24).ok);
        QVERIFY(v10->isUp());

        QCOMPARE(pings(t, a, "10.0.10.254"), 4); // the switch answers on its VLAN interface
        t.sim().clearTrace();
        QCOMPARE(pings(t, a, "10.0.20.1"), 0);
        QVERIFY(hasDrop(t, "IP routing disabled"));
        QVERIFY(messages(t).contains("IP routing is disabled: this switch will not forward between its networks"));
        QVERIFY(mls->setIpRouting(true).ok);
        QVERIFY(t.diagnostics().empty()); // including: the PCs' gateways are found on the VLAN interfaces
        QCOMPARE(pings(t, a, "10.0.20.1"), 4);
        QCOMPARE(pings(t, mls, "10.0.20.1", 5), 5);

        // A VLAN interface is up only while a port in its VLAN is up.
        t.removeLink(b->nic().link->id);
        QVERIFY(!v20->isUp());
        QCOMPARE(int(mls->routingTable().size()), 1);
        Interface *v30 = nullptr;
        QVERIFY(mls->createVlanInterface(30, &v30).ok);
        QVERIFY(!v30->isUp()); // VLAN 30 does not even exist
        // VLAN interfaces follow the physical ports, ordered by VLAN.
        const auto &ifs = mls->interfaces();
        QCOMPARE(ifs[ifs.size() - 3].get(), v10);
        QCOMPARE(ifs[ifs.size() - 1].get(), v30);
        mls->removeVlanInterface(20);
        QVERIFY(!mls->vlanInterfaceFor(20));
        QCOMPARE(ifs.back().get(), v30);

        // Routed port and VLAN interface together.
        mls->setSwitchport(port(mls, 5), false);
        QVERIFY(mls->setInterfaceAddress(port(mls, 5), ip("172.16.0.1"), 30).ok);
        Router *r = addRouter(t);
        configure(r, 0, "172.16.0.2", 30);
        t.connect(port(mls, 5), port(r, 0));
        r->addStaticRoute(Ipv4Network(ip("10.0.0.0"), 8), ip("172.16.0.1"));
        QCOMPARE(pings(t, r, "10.0.10.1", 5), 5);
    }
    void layer2SwitchManagement()
    {
        Topology t;
        Switch *sw = addSwitch(t);
        Pc *pc = addPc(t, "10.0.0.5", 24, "10.0.0.1");
        Router *r = addRouter(t);
        Pc *remote = addPc(t, "10.0.9.5", 24, "10.0.9.1");
        configure(r, 0, "10.0.0.1", 24);
        configure(r, 1, "10.0.9.1", 24);
        t.connect(pc->nic(), port(sw, 0));
        t.connect(port(r, 0), port(sw, 1));
        t.connect(port(r, 1), remote->nic());

        Interface *vlan1 = nullptr;
        QVERIFY(sw->createVlanInterface(1, &vlan1).ok);
        QVERIFY(!vlan1->adminUp); // Vlan1 is shut down by default
        QVERIFY(sw->setInterfaceAddress(*vlan1, ip("10.0.0.2"), 24).ok);
        QCOMPARE(pings(t, pc, "10.0.0.2"), 0);
        sw->setAdminUp(*vlan1, true);
        QCOMPARE(pings(t, pc, "10.0.0.2"), 4);
        QCOMPARE(pings(t, remote, "10.0.0.2"), 0); // the switch has no way back yet
        QVERIFY(sw->addStaticRoute(Ipv4Network(ip("0.0.0.0"), 0), ip("10.0.0.1")).ok); // ip default-gateway
        QCOMPARE(pings(t, remote, "10.0.0.2"), 4);
        QCOMPARE(pings(t, sw, "10.0.9.5", 5), 5);
        // It is still a layer 2 switch.
        QCOMPARE(sw->setIpRouting(true).error, QString("A layer 2 switch cannot route"));
        QCOMPARE(sw->setSwitchport(port(sw, 3), false).error, QString("A layer 2 switch has no routed ports"));
        QVERIFY(!sw->isLayer3());
        QCOMPARE(messages(t), QStringList());
    }
    void fileRoundTrip()
    {
        TwoSwitches l;
        Router *r = addRouter(l.t);
        l.t.connect(port(r, 0), port(l.s1, 22));
        l.s1->setTrunk(port(l.s1, 22), true);
        l.s1->setNativeVlan(port(l.s1, 22), 99);
        l.s1->setAllowedVlans(port(l.s1, 22), {10, 20, 30, 31, 32});
        l.s1->createVlan(10, "Sales");
        r->setAdminUp(port(r, 0), true);
        Interface *sub = nullptr, *nativeSub = nullptr, *svi = nullptr;
        r->addSubinterface(port(r, 0), 10, &sub);
        r->setEncapsulation(*sub, 10);
        r->setInterfaceAddress(*sub, ip("10.0.10.254"), 24);
        r->addSubinterface(port(r, 0), 99, &nativeSub);
        r->setEncapsulation(*nativeSub, 99, true);
        l.s2->createVlanInterface(20, &svi);
        l.s2->setInterfaceAddress(*svi, ip("10.0.20.50"), 24);
        l.s2->addStaticRoute(Ipv4Network(ip("0.0.0.0"), 0), ip("10.0.20.254"));

        const QJsonObject saved = toJson(l.t);
        Topology loaded;
        const Result result = fromJson(saved, loaded);
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(QJsonDocument(toJson(loaded)).toJson(), QJsonDocument(saved).toJson());
        auto *s1 = static_cast<Switch *>(loaded.device(l.s1->id()));
        QCOMPARE(s1->vlans().value(10), QString("Sales"));
        QCOMPARE(port(s1, 0).accessVlan, 10);
        QCOMPARE(port(s1, 22).mode, SwitchportMode::Trunk);
        QCOMPARE(port(s1, 22).nativeVlan, 99);
        QCOMPARE(port(s1, 22).allowedVlans, QSet<int>({10, 20, 30, 31, 32}));
        Router *lr = static_cast<Router *>(loaded.device(r->id()));
        QCOMPARE(named(lr, "GigabitEthernet0/0.10").dot1q, 10);
        QCOMPARE(named(lr, "GigabitEthernet0/0.10").address, ip("10.0.10.254"));
        QVERIFY(named(lr, "GigabitEthernet0/0.99").dot1qNative);
        auto *s2 = static_cast<Switch *>(loaded.device(l.s2->id()));
        QCOMPARE(s2->vlanInterfaceFor(20)->address, ip("10.0.20.50"));
        QCOMPARE(int(s2->staticRoutes().size()), 1);
        QCOMPARE(pings(loaded, loaded.device(l.a10->id()), "10.0.10.254"), 4);
    }
    void consoleConfiguresVlans()
    {
        TwoSwitches l;
        IosSession s(*l.s1);
        Console c;
        c.attach(s);
        run(s, {"en", "conf t", "vlan 30"});
        c.take();
        QCOMPARE(s.prompt(), QString("Switch1(config-vlan)#"));
        run(s, {"name Engineering", "exit"});
        QCOMPARE(l.s1->vlans().value(30), QString("Engineering"));
        QCOMPARE(s.prompt(), QString("Switch1(config)#"));
        run(s, {"vlan 5000"});
        QCOMPARE(c.take(), QString("% Invalid VLAN number: use 1 to 4094\n"));
        run(s, {"int fa0/3", "switchport mode access", "switchport access vlan 40"});
        QCOMPARE(c.take(), QString("% Access VLAN does not exist. Creating vlan 40\n"));
        QCOMPARE(port(l.s1, 2).accessVlan, 40);
        run(s, {"int fa0/4", "switchport mode trunk", "switchport trunk native vlan 99", "switchport trunk allowed vlan 10,20,30-32"});
        QCOMPARE(port(l.s1, 3).mode, SwitchportMode::Trunk);
        QCOMPARE(port(l.s1, 3).nativeVlan, 99);
        QCOMPARE(port(l.s1, 3).allowedVlans, QSet<int>({10, 20, 30, 31, 32}));
        run(s, {"switchport trunk allowed vlan 10-5"});
        QCOMPARE(c.take(), QString("% Bad VLAN list\n"));
        run(s, {"switchport trunk allowed vlan all"});
        QVERIFY(port(l.s1, 3).allowedVlans.isEmpty());
        // A global command in VLAN mode leaves it.
        run(s, {"vlan 50", "hostname Core"});
        QCOMPARE(s.prompt(), QString("Core(config)#"));

        // Management interface
        run(s, {"interface vlan 10"});
        QCOMPARE(s.prompt(), QString("Core(config-if)#"));
        run(s, {"ip address 10.0.10.50 255.255.255.0", "no shutdown", "switchport mode trunk"});
        QCOMPARE(c.take(), QString("% This command applies only to physical switch ports\n"));
        run(s, {"exit", "ip default-gateway 10.0.10.254"});
        QCOMPARE(l.s1->vlanInterfaceFor(10)->address, ip("10.0.10.50"));
        QCOMPARE(l.s1->staticRoutes()[0].nextHop, ip("10.0.10.254"));
        run(s, {"ip route 1.0.0.0 255.0.0.0 10.0.10.254"}); // not on a layer 2 switch
        QVERIFY(c.take().contains("% Invalid input"));

        run(s, {"do show vlan brief"});
        const QString vlans = c.take();
        QVERIFY2(vlans.contains("1    default                          active    Fa0/5, Fa0/6, Fa0/7, Fa0/8,\n"), qPrintable(vlans));
        QVERIFY(vlans.contains("10   VLAN0010                         active    Fa0/1\n"));
        QVERIFY(vlans.contains("30   Engineering                      active    \n"));
        QVERIFY(vlans.contains("40   VLAN0040                         active    Fa0/3\n"));
        run(s, {"do show interfaces trunk"});
        const QString trunks = c.take();
        QVERIFY2(trunks.contains("Fa0/24      on           802.1q         trunking      1\n"), qPrintable(trunks));
        QVERIFY(trunks.contains("Fa0/24      1-4094\n"));
        QVERIFY(!trunks.contains("Fa0/4 ")); // trunk mode, but not connected
        run(s, {"do show running-config"});
        const QString config = c.take();
        QVERIFY2(config.contains("vlan 30\n name Engineering\n!\n"), qPrintable(config));
        QVERIFY(config.contains("interface FastEthernet0/1\n switchport access vlan 10\n!\n"));
        QVERIFY(config.contains("interface FastEthernet0/4\n switchport trunk native vlan 99\n switchport mode trunk\n!\n"));
        QVERIFY(config.contains("interface Vlan10\n ip address 10.0.10.50 255.255.255.0\n!\n"));
        QVERIFY(config.contains("ip default-gateway 10.0.10.254\n"));
        QVERIFY(!config.contains("ip route"));
        run(s, {"do show ip interface brief"});
        QVERIFY(c.take().contains("Vlan10                 10.0.10.50      YES manual up                    up"));
        l.t.sim().clearTrace();
        QCOMPARE(pings(l.t, l.a10, "10.0.10.50"), 4);
        run(s, {"do show mac address-table"});
        QVERIFY(c.take().contains(QString("  10    %1    DYNAMIC     Fa0/1\n").arg(l.a10->nic().mac.toCiscoString())));

        run(s, {"no interface vlan 10", "no vlan 30", "no vlan 1", "no interface fa0/1"});
        QVERIFY(!l.s1->vlanInterfaceFor(10));
        QVERIFY(!l.s1->vlans().contains(30));
        const QString errors = c.take();
        QVERIFY(errors.contains("% The default VLAN 1 cannot be removed"));
        QVERIFY(errors.contains("% Removal of physical interfaces is not permitted"));
        run(s, {"no ip default-gateway"});
        QVERIFY(l.s1->staticRoutes().empty());
    }
    void consoleRouterSubinterfaces()
    {
        TwoSwitches l;
        Router *r = addRouter(l.t);
        l.t.connect(port(r, 0), port(l.s1, 22));
        l.s1->setTrunk(port(l.s1, 22), true);
        IosSession s(*r);
        Console c;
        c.attach(s);
        run(s, {"en", "conf t", "int g0/0", "no shut", "int g0/0.10"});
        QCOMPARE(s.prompt(), QString("Router1(config-subif)#"));
        c.take();
        run(s, {"ip address 10.0.10.254 255.255.255.0"});
        QCOMPARE(c.take(), QString("% Configure the VLAN of this subinterface first (encapsulation dot1Q)\n"));
        run(s, {"encapsulation dot1Q 10", "ip address 10.0.10.254 255.255.255.0",
                "interface gig 0/0.20", "encap dot1q 20", "ip add 10.0.20.254 255.255.255.0",
                "int g0/0.99", "encapsulation dot1Q 99 native", "end"});
        QCOMPARE(c.take(), QString());
        QCOMPARE(named(r, "GigabitEthernet0/0.20").address, ip("10.0.20.254"));
        QVERIFY(named(r, "GigabitEthernet0/0.99").dot1qNative);
        QCOMPARE(pings(l.t, l.a10, "10.0.20.2"), 4);
        run(s, {"show running-config"});
        const QString config = c.take();
        QVERIFY2(config.contains("interface GigabitEthernet0/0.10\n encapsulation dot1Q 10\n ip address 10.0.10.254 255.255.255.0\n!\n"), qPrintable(config));
        QVERIFY(config.contains("interface GigabitEthernet0/0.99\n encapsulation dot1Q 99 native\n no ip address\n!\n"));
        run(s, {"show ip route"});
        QVERIFY(c.take().contains("C    10.0.10.0/24 is directly connected, GigabitEthernet0/0.10\n"));
        run(s, {"conf t", "no interface g0/0.20", "int g0/7.1", "interface vlan 10", "vlan 10"});
        QVERIFY(!r->interface("GigabitEthernet0/0.20"));
        const QString errors = c.take();
        QCOMPARE(errors.count("%Invalid interface type and number"), 2); // no such port; routers have no VLAN interfaces
        QVERIFY(errors.contains("% Invalid input"));                     // nor a VLAN database
        QCOMPARE(expandInterfaceName("vlan10"), std::optional<QString>("Vlan10"));
        QCOMPARE(expandInterfaceName("vl 7"), std::optional<QString>("Vlan7"));
        QCOMPARE(expandInterfaceName("g0/0.10"), std::optional<QString>("GigabitEthernet0/0.10"));
        QVERIFY(!expandInterfaceName("vlan1/2"));
        QVERIFY(!expandInterfaceName("vlan10.5"));
    }
    void layer3SwitchConsole()
    {
        Topology t;
        auto *mls = static_cast<MultilayerSwitch *>(t.addDevice(*findModel("3560-24PS")));
        Pc *a = addPc(t, "10.0.10.1", 24, "10.0.10.254");
        Pc *b = addPc(t, "10.0.20.1", 24, "10.0.20.254");
        t.connect(a->nic(), port(mls, 0));
        t.connect(b->nic(), port(mls, 1));
        IosSession s(*mls);
        Console c;
        c.attach(s);
        run(s, {"en", "conf t", "vlan 10", "vlan 20", "int fa0/1", "switchport access vlan 10", "int fa0/2",
                "switchport access vlan 20", "int vlan 10", "ip address 10.0.10.254 255.255.255.0",
                "int vlan 20", "ip address 10.0.20.254 255.255.255.0", "exit", "ip routing",
                "int fa0/24", "switchport trunk encapsulation dot1q", "switchport mode trunk", "end"});
        QCOMPARE(c.take(), QString("Enter configuration commands, one per line.  End with CNTL/Z.\n"));
        QCOMPARE(pings(t, a, "10.0.20.1"), 4);
        run(s, {"show ip route"});
        const QString routes = c.take();
        QVERIFY2(routes.contains("C    10.0.10.0/24 is directly connected, Vlan10\n"), qPrintable(routes));
        run(s, {"show running-config"});
        const QString config = c.take();
        QVERIFY(config.contains("ip routing\n"));
        QVERIFY(config.contains("interface Vlan20\n ip address 10.0.20.254 255.255.255.0\n!\n"));
        QVERIFY(config.contains("interface FastEthernet0/24\n switchport trunk encapsulation dot1q\n switchport mode trunk\n!\n"));
    }
};

QTEST_APPLESS_MAIN(TestVlan)
#include "tst_vlan.moc"
