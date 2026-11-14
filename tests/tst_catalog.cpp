#include "testutil.h"

#include "core/multilayerswitch.h"
#include "core/serializer.h"

#include <QJsonArray>
#include <QJsonDocument>

using namespace sim;
using namespace testutil;

static Device *add(Topology &t, const char *model) { return t.addDevice(*findModel(model)); }
static Interface &named(Device *d, const char *name)
{
    Interface *i = d->interface(name);
    Q_ASSERT(i);
    return *i;
}
static QStringList messages(const Topology &t)
{
    QStringList out;
    for (const Diagnostic &d : t.diagnostics())
        out << d.message;
    return out;
}
static int pingCount(Topology &t, Device *from, const char *target, int count = 4)
{
    PingProcess ping(ipHostOf(*from), ip(target), count);
    int received = -1;
    ping.onFinished = [&](int, int r, Time, Time, Time) { received = r; };
    ping.start();
    t.sim().runUntilIdle();
    return received;
}
static QStringList portNames(Device *d)
{
    QStringList names;
    for (const auto &i : d->interfaces())
        names << i->shortName();
    return names;
}

class TestCatalog : public QObject {
    Q_OBJECT
private slots:
    void models()
    {
        Topology t;
        QCOMPARE(add(t, "Laptop-PT")->hostname, QString("Laptop1"));
        QCOMPARE(add(t, "Server-PT")->hostname, QString("Server1"));
        QCOMPARE(add(t, "Hub-PT")->hostname, QString("Hub1"));
        QCOMPARE(add(t, "3560-24PS")->hostname, QString("MLSwitch1"));
        Device *r1 = add(t, "2911");
        Device *r2 = add(t, "1941");
        QCOMPARE(r1->hostname, QString("Router1"));
        QCOMPARE(r2->hostname, QString("Router2"));
        QCOMPARE(portNames(r1), QStringList({"Gi0/0", "Gi0/1", "Gi0/2"}));
        QCOMPARE(portNames(add(t, "ISR4331")), QStringList({"Gi0/0/0", "Gi0/0/1", "Gi0/0/2"}));
        QCOMPARE(portNames(add(t, "2811")), QStringList({"Fa0/0", "Fa0/1"}));
        QCOMPARE(add(t, "2950-24")->interfaces().size(), size_t(24));
        Device *spt = add(t, "Switch-PT");
        QCOMPARE(named(spt, "FastEthernet3/1").media, PortMedia::Copper);
        QCOMPARE(named(spt, "FastEthernet4/1").media, PortMedia::Fiber);
        QCOMPARE(add(t, "Hub-PT")->interfaces().size(), size_t(8));
        QVERIFY(!findModel("nope"));
        QCOMPARE(findModel("pc-pt")->id, QString("PC-PT"));
        for (const DeviceModel &m : deviceModels()) // every model can be instantiated
            QVERIFY2(t.addDevice(m) != nullptr, qPrintable(m.id));
        // Legacy defaults stay stable: files without a model rely on them.
        QCOMPARE(portNames(t.addDevice(DeviceKind::Router)).size(), 4);
    }
    void automaticCable_data()
    {
        QTest::addColumn<QString>("a");
        QTest::addColumn<QString>("b");
        QTest::addColumn<QString>("cable");
        QTest::newRow("pc-switch") << "PC-PT" << "2960-24TT" << "straight";
        QTest::newRow("pc-hub") << "PC-PT" << "Hub-PT" << "straight";
        QTest::newRow("router-switch") << "2911" << "2960-24TT" << "straight";
        QTest::newRow("router-l3switch") << "2911" << "3560-24PS" << "straight";
        QTest::newRow("switch-switch") << "2960-24TT" << "2950-24" << "cross";
        QTest::newRow("switch-hub") << "2960-24TT" << "Hub-PT" << "cross";
        QTest::newRow("pc-pc") << "PC-PT" << "Laptop-PT" << "cross";
        QTest::newRow("pc-router") << "Server-PT" << "1941" << "cross";
        QTest::newRow("router-router") << "2911" << "2811" << "cross";
    }
    void automaticCable()
    {
        QFETCH(QString, a);
        QFETCH(QString, b);
        QFETCH(QString, cable);
        Topology t;
        Device *da = t.addDevice(*findModel(a));
        Device *db = t.addDevice(*findModel(b));
        const auto pair = t.freePortPair(*da, *db, std::nullopt);
        QVERIFY(pair.has_value());
        QVERIFY(t.connect(*pair->first, *pair->second).ok);
        QCOMPARE(cableTypeName(t.links()[0]->type), cable);
        QVERIFY(t.links()[0]->compatible());
    }
    void wrongCableKeepsLinkDown()
    {
        Topology t;
        Pc *a = addPc(t, "10.0.0.1", 24);
        Pc *b = addPc(t, "10.0.0.2", 24);
        QVERIFY(t.connect(a->nic(), b->nic(), CableType::CopperStraight).ok); // needs a crossover
        QVERIFY(!a->nic().isUp());
        QVERIFY(!b->nic().isUp());
        QCOMPARE(pingCount(t, a, "10.0.0.2"), 0);
        QVERIFY(hasDrop(t, "interface down"));
        QCOMPARE(messages(t), QStringList({"Wrong cable between FastEthernet0 and PC2 FastEthernet0: "
                                           "this needs a crossover cable, not straight-through"}));
        const int id = t.links()[0]->id;
        QVERIFY(!t.setLinkCable(id, CableType::Fiber).ok);
        QVERIFY(!t.setLinkCable(id, CableType::Serial).ok);
        QVERIFY(!t.setLinkCable(999, CableType::CopperCross).ok);
        QVERIFY(t.setLinkCable(id, CableType::CopperCross).ok);
        QVERIFY(a->nic().isUp());
        QCOMPARE(pingCount(t, a, "10.0.0.2"), 4);
        QCOMPARE(messages(t), QStringList());
        QVERIFY(t.setLinkCable(id, CableType::CopperStraight).ok);
        QVERIFY(!a->nic().isUp());
        QVERIFY(t.setLinkCable(id, std::nullopt).ok); // automatic
        QVERIFY(a->nic().isUp());
    }
    void cableMustFitThePort()
    {
        Topology t;
        Device *sw = add(t, "Switch-PT");
        Pc *pc = addPc(t, "10.0.0.1", 24);
        QCOMPARE(t.connect(pc->nic(), named(sw, "FastEthernet0/1"), CableType::Fiber).error,
                 QString("A fibre cable does not fit FastEthernet0 (a copper port)"));
        QCOMPARE(t.connect(pc->nic(), named(sw, "FastEthernet4/1")).error,
                 QString("No cable fits both ports: FastEthernet0 is a copper port, FastEthernet4/1 is a fibre port"));
        QCOMPARE(t.connect(pc->nic(), named(sw, "FastEthernet4/1"), CableType::CopperStraight).error,
                 QString("A straight-through cable does not fit FastEthernet4/1 (a fibre port)"));
        QVERIFY(t.links().empty());

        QString error;
        Device *router = add(t, "2911");
        QVERIFY(!t.freePortPair(*router, *sw, CableType::Serial, &error));
        QCOMPARE(error, QString("Router1 has no free serial port"));
        QVERIFY(!t.freePortPair(*sw, *pc, CableType::Fiber, &error));
        QCOMPARE(error, QString("PC1 has no free fibre port"));
        // Automatic choice skips the fibre ports when the other side is copper.
        const auto pair = t.freePortPair(*sw, *pc, std::nullopt);
        QVERIFY(pair.has_value());
        QCOMPARE(pair->first->name, QString("FastEthernet0/1"));
    }
    void modules()
    {
        Topology t;
        Device *r1 = add(t, "2911");
        Device *r2 = add(t, "ISR4331");
        int changes = 0;
        t.onChanged = [&] { ++changes; };
        QVERIFY(t.setModule(*r1, 1, "HWIC-2T").ok);
        QCOMPARE(changes, 1);
        QVERIFY(t.setModule(*r1, 0, "HWIC-1GE-SFP").ok);
        QCOMPARE(portNames(r1), QStringList({"Gi0/0", "Gi0/1", "Gi0/2", "Gi0/0/0", "Se0/1/0", "Se0/1/1"}));
        QCOMPARE(named(r1, "Serial0/1/0").media, PortMedia::Serial);
        QCOMPARE(named(r1, "GigabitEthernet0/0/0").media, PortMedia::Fiber);
        QVERIFY(!named(r1, "Serial0/1/0").adminUp);
        QCOMPARE(r1->moduleInSlot(1), QString("HWIC-2T"));

        QCOMPARE(t.setModule(*r1, 4, "HWIC-2T").error, QString("Module HWIC-2T does not fit slot 4 of a 2911"));
        QCOMPARE(t.setModule(*r2, 1, "HWIC-2T").error, QString("Module HWIC-2T does not fit slot 1 of a ISR 4331"));
        QVERIFY(!t.setModule(*r1, 0, "NIM-2T").ok);
        QVERIFY(!t.setModule(*r1, 0, "bogus").ok);
        QVERIFY(!t.setModule(*add(t, "PC-PT"), 0, "HWIC-2T").ok);
        QVERIFY(t.setModule(*r2, 1, "NIM-2T").ok); // 4331 slots are numbered from 1
        QCOMPARE(portNames(r2).last(), QString("Se0/1/1"));

        // Serial link between the two routers, addressed and pinged.
        Router *a = static_cast<Router *>(r1), *b = static_cast<Router *>(r2);
        Interface &sa = named(r1, "Serial0/1/0"), &sb = named(r2, "Serial0/1/0");
        QVERIFY(t.connect(sa, sb).ok);
        QCOMPARE(t.links()[0]->type, CableType::Serial);
        QVERIFY(a->setInterfaceAddress(sa, ip("10.1.1.1"), 30).ok);
        QVERIFY(b->setInterfaceAddress(sb, ip("10.1.1.2"), 30).ok);
        a->setAdminUp(sa, true);
        b->setAdminUp(sb, true);
        QCOMPARE(pingCount(t, r1, "10.1.1.2", 5), 5);
        for (const TraceEntry &e : t.sim().traceLog())
            QVERIFY2(!e.frame.isArp(), "serial links are point-to-point: no ARP");
        QVERIFY(a->ip().arpTable().empty());

        // Swapping the module unplugs its cable and forgets the addresses.
        QVERIFY(t.setModule(*r1, 1, "HWIC-1FE").ok);
        QVERIFY(t.links().empty());
        QVERIFY(!sb.link);
        QVERIFY(!r1->interface("Serial0/1/0"));
        QVERIFY(r1->interface("FastEthernet0/1/0"));
        QCOMPARE(int(a->routingTable().size()), 0);
        QVERIFY(t.setModule(*r1, 1, "").ok); // empty the slot
        QCOMPARE(portNames(r1), QStringList({"Gi0/0", "Gi0/1", "Gi0/2", "Gi0/0/0"}));
        QCOMPARE(pingCount(t, r2, "10.1.1.1", 2), 0);
    }
    void fibre()
    {
        Topology t;
        Device *sw = add(t, "Switch-PT");
        Router *r = static_cast<Router *>(add(t, "1941"));
        Pc *pc = addPc(t, "10.0.0.10", 24, "10.0.0.1");
        QVERIFY(t.setModule(*r, 0, "HWIC-1GE-SFP").ok);
        Interface &fibre = named(r, "GigabitEthernet0/0/0");
        QVERIFY(t.connect(fibre, named(sw, "FastEthernet4/1")).ok);
        QCOMPARE(t.links()[0]->type, CableType::Fiber);
        QVERIFY(t.connect(pc->nic(), named(sw, "FastEthernet0/1")).ok);
        QVERIFY(r->setInterfaceAddress(fibre, ip("10.0.0.1"), 24).ok);
        r->setAdminUp(fibre, true);
        QCOMPARE(pingCount(t, pc, "10.0.0.1"), 4);
    }
    void hub()
    {
        Topology t;
        Device *hub = add(t, "Hub-PT");
        Pc *a = addPc(t, "10.0.0.1", 24, "10.0.0.254");
        Pc *b = addPc(t, "10.0.0.2", 24);
        Pc *c = addPc(t, "10.0.0.3", 24);
        Router *r = addRouter(t);
        configure(r, 0, "10.0.0.254", 24);
        for (Device *d : std::initializer_list<Device *>{a, b, c, r}) {
            const auto pair = t.freePortPair(*d, *hub, std::nullopt);
            QVERIFY(t.connect(*pair->first, *pair->second).ok);
        }
        QCOMPARE(pingCount(t, a, "10.0.0.2"), 4);
        // A hub repeats unicast frames to everyone: the bystander sees and discards them.
        QVERIFY(hasDrop(t, "not for this device"));
        QVERIFY(messages(t).filter("Gateway").isEmpty()); // the router is found through the hub
        QCOMPARE(int(t.broadcastDomain(a->nic()).size()), 3);
    }
    void multilayerSwitch()
    {
        Topology t;
        auto *mls = static_cast<MultilayerSwitch *>(add(t, "3560-24PS"));
        Pc *a = addPc(t, "10.0.1.10", 24, "10.0.1.1");
        Pc *b = addPc(t, "10.0.1.11", 24, "10.0.1.1");
        Pc *c = addPc(t, "10.0.2.10", 24, "10.0.2.1");
        Interface &p1 = port(mls, 0), &p2 = port(mls, 1), &p3 = port(mls, 2), &p4 = port(mls, 3);
        QVERIFY(t.connect(a->nic(), p1).ok);
        QVERIFY(t.connect(b->nic(), p2).ok);
        QVERIFY(t.connect(c->nic(), p3).ok);
        QVERIFY(p1.switchport && p1.adminUp);

        // Switchports bridge like a layer 2 switch.
        QCOMPARE(pingCount(t, a, "10.0.1.11"), 4);
        QCOMPARE(int(mls->bridge().table().size()), 2);
        QCOMPARE(mls->setInterfaceAddress(p1, ip("10.0.1.1"), 24).error,
                 QString("IP addresses may not be configured on L2 links"));

        // Routed ports: a, c each on their own routed port.
        mls->setSwitchport(p1, false);
        mls->setSwitchport(p3, false);
        QVERIFY(mls->bridge().table().size() <= 1);
        QVERIFY(mls->setInterfaceAddress(p1, ip("10.0.1.1"), 24).ok);
        QVERIFY(mls->setInterfaceAddress(p3, ip("10.0.2.1"), 24).ok);
        QCOMPARE(pingCount(t, a, "10.0.1.1"), 4); // answers for itself
        t.sim().clearTrace();
        QCOMPARE(pingCount(t, a, "10.0.2.10"), 0);
        QVERIFY(hasDrop(t, "IP routing disabled"));
        QVERIFY(messages(t).contains("IP routing is disabled: this switch will not forward between its networks"));

        mls->setIpRouting(true);
        QCOMPARE(pingCount(t, a, "10.0.2.10"), 4);
        QVERIFY(!messages(t).join('|').contains("IP routing"));
        // b is still on a switchport with no routed port in its broadcast domain.
        QCOMPARE(pingCount(t, b, "10.0.2.10"), 0);

        // Back to a switchport: the address goes away.
        mls->setSwitchport(p1, true);
        QVERIFY(!p1.hasAddress);
        QCOMPARE(pingCount(t, a, "10.0.1.11"), 4);
        Q_UNUSED(p4);
    }
    void fileRoundTrip()
    {
        Topology t;
        Device *r1 = add(t, "2911");
        Device *r2 = add(t, "1941");
        auto *mls = static_cast<MultilayerSwitch *>(add(t, "3560-24PS"));
        Device *laptop = add(t, "Laptop-PT");
        Device *hub = add(t, "Hub-PT");
        t.setModule(*r1, 2, "HWIC-2T");
        t.setModule(*r2, 0, "HWIC-2T");
        t.connect(named(r1, "Serial0/2/1"), named(r2, "Serial0/0/0"));
        static_cast<Router *>(r1)->setInterfaceAddress(named(r1, "Serial0/2/1"), ip("10.9.9.1"), 30);
        named(r1, "Serial0/2/1").clockRate = 64000;
        t.connect(named(laptop, "FastEthernet0"), named(hub, "FastEthernet0"));
        t.connect(named(hub, "FastEthernet1"), port(mls, 0), CableType::CopperStraight); // deliberately wrong
        mls->setSwitchport(port(mls, 5), false);
        mls->setInterfaceAddress(port(mls, 5), ip("172.16.0.1"), 24);
        mls->setIpRouting(true);

        const QJsonObject saved = toJson(t);
        QCOMPARE(saved["version"].toInt(), 2);
        Topology loaded;
        const Result r = fromJson(saved, loaded);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(QJsonDocument(toJson(loaded)).toJson(), QJsonDocument(saved).toJson());
        Device *l1 = loaded.device(r1->id());
        QCOMPARE(l1->model().id, QString("2911"));
        QCOMPARE(l1->moduleInSlot(2), QString("HWIC-2T"));
        QCOMPARE(named(l1, "Serial0/2/1").address, ip("10.9.9.1"));
        QCOMPARE(named(l1, "Serial0/2/1").clockRate, quint32(64000));
        QCOMPARE(named(l1, "Serial0/2/1").link->type, CableType::Serial);
        auto *lm = static_cast<MultilayerSwitch *>(loaded.device(mls->id()));
        QVERIFY(lm->ipRouting);
        QVERIFY(!port(lm, 5).switchport);
        QVERIFY(port(lm, 4).switchport);
        QVERIFY(!port(lm, 0).link->compatible()); // the wrong cable is preserved
        QCOMPARE(loaded.device(laptop->id())->model().id, QString("Laptop-PT"));
    }
    void oldFilesStillLoad()
    {
        // Version 1: no models, no cable types.
        const char *v1 = R"({"version":1,"devices":[
            {"id":1,"kind":"pc","hostname":"A","x":0,"y":0,"gateway":"10.0.0.1",
             "interfaces":[{"name":"FastEthernet0","adminUp":true,"address":"10.0.0.5","prefix":24}]},
            {"id":2,"kind":"switch","hostname":"S","x":0,"y":0,"interfaces":[]},
            {"id":3,"kind":"router","hostname":"R","x":0,"y":0,
             "interfaces":[{"name":"GigabitEthernet0/3","adminUp":true,"address":"10.0.0.1","prefix":24}],"routes":[]},
            {"id":4,"kind":"switch","hostname":"S2","x":0,"y":0,"interfaces":[]}],
          "links":[{"a":{"device":1,"interface":"FastEthernet0"},"b":{"device":2,"interface":"FastEthernet0/1"}},
                   {"a":{"device":2,"interface":"GigabitEthernet0/1"},"b":{"device":3,"interface":"GigabitEthernet0/3"}},
                   {"a":{"device":2,"interface":"FastEthernet0/2"},"b":{"device":4,"interface":"FastEthernet0/2"}}]})";
        Topology t;
        const Result r = fromJson(QJsonDocument::fromJson(v1).object(), t);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(t.device(3)->model().id, QString("Router-Generic"));
        for (const auto &l : t.links())
            QVERIFY(l->compatible()); // cables were chosen automatically
        QCOMPARE(t.links()[2]->type, CableType::CopperCross);
        QCOMPARE(pingCount(t, t.device(1), "10.0.0.1"), 4);

        QJsonObject bad = QJsonDocument::fromJson(v1).object();
        QJsonArray devices = bad["devices"].toArray();
        QJsonObject d = devices[2].toObject();
        d["model"] = "9999";
        devices[2] = d;
        bad["devices"] = devices;
        QCOMPARE(fromJson(bad, t).error, QString("Unknown device model 9999"));
        d["model"] = "PC-PT"; // model of another kind
        devices[2] = d;
        bad["devices"] = devices;
        QVERIFY(!fromJson(bad, t).ok);
        QCOMPARE(t.devices().size(), size_t(4));

        QJsonObject badCable = QJsonDocument::fromJson(v1).object();
        QJsonArray links = badCable["links"].toArray();
        QJsonObject l = links[0].toObject();
        l["cable"] = "rope";
        links[0] = l;
        badCable["links"] = links;
        QCOMPARE(fromJson(badCable, t).error, QString("Unknown cable type rope"));
    }
};

QTEST_APPLESS_MAIN(TestCatalog)
#include "tst_catalog.moc"
