#include "testutil.h"

#include "core/multilayerswitch.h"
#include "core/placeholder.h"
#include "core/serializer.h"

#include <QJsonArray>
#include <QFile>
#include <QJsonDocument>

using namespace sim;
using namespace testutil;

static QStringList messages(const Topology &t)
{
    QStringList out;
    for (const Diagnostic &d : t.diagnostics())
        out << d.message;
    return out;
}

// A router and a cloud NetSim keeps but does not simulate.
struct PlaceholderLab {
    Topology t;
    Router *r;
    PlaceholderDevice *cloud;
    Interface *console; // the router's console port: kept, not simulated
    PlaceholderLab()
    {
        r = addRouter(t);
        cloud = t.addPlaceholder("Cloud", "Cloud-PT");
        cloud->addPort("Ethernet6", "eCopperFastEthernet");
        cloud->addPort("Console", "eConsole");
        console = &r->addOtherPort("Console", "eConsole");
    }
};

class TestSerializer : public QObject {
    Q_OBJECT
private slots:
    void roundTrip()
    {
        ThreeRouterLab l;
        l.pc1->name = "Alice";
        l.pc1->x = 12.5;
        port(l.r1, 0).description = "LAN side";
        const QJsonObject saved = toJson(l.t);

        Topology loaded;
        int notifications = 0;
        loaded.onChanged = [&] { ++notifications; };
        QVERIFY(fromJson(saved, loaded).ok);
        QCOMPARE(notifications, 1);
        QCOMPARE(QJsonDocument(toJson(loaded)).toJson(), QJsonDocument(saved).toJson());
        QCOMPARE(loaded.devices().size(), size_t(5));
        QCOMPARE(loaded.links().size(), size_t(4));
        QCOMPARE(loaded.device(l.pc1->id())->name, QString("Alice"));

        PingProcess ping(ipHostOf(*loaded.device(l.pc1->id())), ip("10.0.4.10"), 4);
        int received = 0;
        ping.onFinished = [&](int, int r, Time, Time, Time) { received = r; };
        ping.start();
        QVERIFY(loaded.sim().runUntilIdle());
        QCOMPARE(received, 4);

        // New devices after a load do not collide with loaded ids.
        Device *extra = loaded.addDevice(DeviceKind::Pc);
        QCOMPARE(extra->id(), 6);
    }

    // ---- version 2 files, saved before models matched Packet Tracer ----
    static QJsonObject parse(const char *text) { return QJsonDocument::fromJson(text).object(); }
    static Interface &named(Device *dev, const char *name)
    {
        Interface *iface = dev->interface(QString::fromLatin1(name));
        if (!iface)
            qFatal("no port %s on %s", name, qPrintable(dev->name));
        return *iface;
    }

    void writesVersion3()
    {
        QCOMPARE(kFileVersion, 3);
        Topology t;
        t.addDevice(DeviceKind::Pc);
        QCOMPARE(toJson(t)["version"].toInt(), 3);
    }
    void genericRouterBecomesRouterPt()
    {
        const char *v2 = R"({"version":2,"devices":[
            {"id":1,"kind":"router","model":"Router-Generic","hostname":"R","x":0,"y":0,
             "interfaces":[{"name":"GigabitEthernet0/1","adminUp":true,"address":"10.0.1.1","prefix":24},
                           {"name":"GigabitEthernet0/3","adminUp":true}],"routes":[]},
            {"id":2,"kind":"pc","model":"PC-PT","hostname":"PC","x":0,"y":0,"interfaces":[{"name":"FastEthernet0","adminUp":true}]},
            {"id":3,"kind":"pc","model":"PC-PT","hostname":"PC2","x":0,"y":0,"interfaces":[{"name":"FastEthernet0","adminUp":true}]}],
          "links":[{"a":{"device":1,"interface":"GigabitEthernet0/3"},"b":{"device":2,"interface":"FastEthernet0"},"cable":"cross"},
                   {"a":{"device":1,"interface":"GigabitEthernet0/1"},"b":{"device":3,"interface":"FastEthernet0"},"cable":"cross"}]})";
        Topology t;
        QStringList warnings;
        const Result r = fromJson(parse(v2), t, &warnings);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(warnings, QStringList());
        Device *router = t.device(1);
        QCOMPARE(router->model().id, QString("Router-PT"));
        // Generic ports 0/0..0/3 become the copper Ethernet ports of Router-PT in layout order.
        const QString second = router->model().moduleSlots[1].label; // 0/1 -> the second copper port
        Interface &mapped1 = *router->interface("FastEthernet" + second + "/0");
        QVERIFY(mapped1.hasAddress);
        QCOMPARE(mapped1.address, ip("10.0.1.1"));
        QVERIFY(mapped1.link);
        QCOMPARE(mapped1.peer()->device->id(), 3);
        Interface *cabled = nullptr;
        for (const auto &iface : router->interfaces()) {
            if (iface->link && iface->peer()->device->id() == 2)
                cabled = iface.get();
        }
        QVERIFY(cabled);
        QCOMPARE(cabled->media, PortMedia::Copper);
    }
    void nameAndHostnameRoundTrip()
    {
        Topology t;
        Device *r = t.addDevice(DeviceKind::Router);
        r->name = QString::fromUtf8("B\u00fcro & Lager");
        r->hostname = "R1";
        const QJsonObject saved = toJson(t);
        QCOMPARE(saved["devices"].toArray()[0].toObject()["name"].toString(), r->name);
        Topology loaded;
        QVERIFY(fromJson(saved, loaded).ok);
        QCOMPARE(loaded.devices()[0]->name, r->name);
        QCOMPARE(loaded.devices()[0]->hostname, QString("R1"));
    }
    void oldFilesNameEqualsHostname()
    {
        const char *v2 = R"({"version":2,"devices":[
            {"id":1,"kind":"router","model":"2911","hostname":"Edge","x":0,"y":0,"interfaces":[]},
            {"id":2,"kind":"pc","model":"PC-PT","hostname":"PC9","x":0,"y":0,"interfaces":[]}],"links":[]})";
        Topology t;
        QVERIFY(fromJson(parse(v2), t).ok);
        QCOMPARE(t.device(1)->name, QString("Edge"));
        QCOMPARE(t.device(1)->hostname, QString("Edge"));
        QCOMPARE(t.device(2)->name, QString("PC9"));
    }
    void kindOnlyRouterBecomesRouterPt()
    {
        const char *v1 = R"({"version":1,"devices":[
            {"id":1,"kind":"router","hostname":"R","x":0,"y":0,"interfaces":[]}],"links":[]})";
        Topology t;
        QVERIFY(fromJson(parse(v1), t).ok);
        QCOMPARE(t.device(1)->model().id, QString("Router-PT"));
    }
    void wirelessCardKeepsItsSsid()
    {
        const char *v2 = R"({"version":2,"devices":[
            {"id":1,"kind":"pc","model":"PC-PT","hostname":"A","x":0,"y":0,
             "modules":[{"slot":0,"module":"NIC-WLAN"}],
             "interfaces":[{"name":"Wireless0","adminUp":true,"ssid":"Lab","wirelessKey":"k","address":"10.0.0.5","prefix":24}]},
            {"id":2,"kind":"pc","model":"Laptop-PT","hostname":"B","x":0,"y":0,
             "modules":[{"slot":0,"module":"NIC-FE"}],
             "interfaces":[{"name":"FastEthernet0","adminUp":true}]},
            {"id":3,"kind":"pc","model":"Laptop-PT","hostname":"C","x":0,"y":0,
             "modules":[{"slot":0,"module":"NIC-WLAN"}],
             "interfaces":[{"name":"Wireless0","adminUp":true,"ssid":"Lab","wirelessKey":"k"}]}],"links":[]})";
        Topology t;
        QStringList warnings;
        QVERIFY(fromJson(parse(v2), t, &warnings).ok);
        QCOMPARE(warnings, QStringList());
        QCOMPARE(t.device(1)->moduleInSlot(0), QString("PT-HOST-NM-1W"));
        QCOMPARE(named(t.device(1), "Wireless0").ssid, QString("Lab"));
        QCOMPARE(named(t.device(1), "Wireless0").address, ip("10.0.0.5"));
        QCOMPARE(t.device(2)->moduleInSlot(0), QString("PT-LAPTOP-NM-1CFE"));
        QCOMPARE(t.device(3)->moduleInSlot(0), QString("PT-LAPTOP-NM-1W"));
    }
    void hwicOneFeBecomesFibre()
    {
        const char *v2 = R"({"version":2,"devices":[
            {"id":1,"kind":"router","model":"2911","hostname":"R1","x":0,"y":0,
             "modules":[{"slot":0,"module":"HWIC-1FE"},{"slot":1,"module":"HWIC-2T"}],
             "interfaces":[{"name":"FastEthernet0/0/0","adminUp":true,"address":"10.0.9.1","prefix":24},
                           {"name":"Serial0/1/0","adminUp":true,"clockRate":64000}],"routes":[]},
            {"id":2,"kind":"router","model":"2911","hostname":"R2","x":0,"y":0,"interfaces":[],"routes":[]},
            {"id":3,"kind":"router","model":"2911","hostname":"R3","x":0,"y":0,
             "modules":[{"slot":1,"module":"HWIC-2T"}],"interfaces":[],"routes":[]}],
          "links":[{"a":{"device":1,"interface":"FastEthernet0/0/0"},"b":{"device":2,"interface":"GigabitEthernet0/0"},"cable":"cross"},
                   {"a":{"device":1,"interface":"Serial0/1/0"},"b":{"device":3,"interface":"Serial0/1/0"},"cable":"serial"}]})";
        Topology t;
        QStringList warnings;
        const Result r = fromJson(parse(v2), t, &warnings);
        QVERIFY2(r.ok, qPrintable(r.error));
        Device *r1 = t.device(1);
        QCOMPARE(r1->moduleInSlot(0), QString("HWIC-1GE-SFP"));
        Interface &fibre = named(r1, "GigabitEthernet0/0/0");
        QCOMPARE(fibre.media, PortMedia::Fiber);
        QCOMPARE(fibre.address, ip("10.0.9.1")); // the address follows the port
        QVERIFY(!fibre.link);                    // the copper cable no longer fits
        QCOMPARE(warnings, QStringList({"R1 FastEthernet0/0/0: cable removed, the port is now fibre"}));
        QCOMPARE(named(r1, "Serial0/1/0").clockRate, quint32(64000));
        QVERIFY(named(r1, "Serial0/1/0").link); // serial cable untouched
    }
    void removedModuleDropsItsCables()
    {
        const char *v2 = R"({"version":2,"devices":[
            {"id":1,"kind":"router","model":"ISR4331","hostname":"Edge","x":0,"y":0,
             "modules":[{"slot":1,"module":"NIM-1GE-SFP"},{"slot":2,"module":"NIM-2T"}],
             "interfaces":[{"name":"GigabitEthernet0/1/0","adminUp":true,"address":"10.1.1.1","prefix":24},
                           {"name":"Serial0/2/0","adminUp":true}],"routes":[]},
            {"id":2,"kind":"router","model":"ISR4331","hostname":"Far","x":0,"y":0,
             "modules":[{"slot":1,"module":"NIM-2T"}],"interfaces":[],"routes":[]}],
          "links":[{"a":{"device":1,"interface":"GigabitEthernet0/1/0"},"b":{"device":2,"interface":"GigabitEthernet0/0/0"},"cable":"fiber"},
                   {"a":{"device":1,"interface":"Serial0/2/0"},"b":{"device":2,"interface":"Serial0/1/0"},"cable":"serial"}]})";
        Topology t;
        QStringList warnings;
        const Result r = fromJson(parse(v2), t, &warnings);
        QVERIFY2(r.ok, qPrintable(r.error));
        Device *edge = t.device(1);
        QCOMPARE(edge->model().id, QString("ISR4331"));
        QCOMPARE(edge->moduleInSlot(2), QString()); // old slot 1 is index 2
        QCOMPARE(edge->moduleInSlot(3), QString("NIM-2T")); // old slot 2 is index 3
        QVERIFY(!edge->interface("GigabitEthernet0/1/0"));
        QVERIFY(named(edge, "Serial0/2/0").link);
        QCOMPARE(t.device(2)->moduleInSlot(2), QString("NIM-2T"));
        QCOMPARE(t.links().size(), size_t(1));
        QCOMPARE(warnings.size(), 3); // module removed, address dropped, cable removed
        QVERIFY(warnings.contains("Edge GigabitEthernet0/1/0: cable removed, the port does not exist on ISR 4331"));
        QVERIFY(warnings.contains("Edge GigabitEthernet0/1/0: settings removed, the port does not exist on ISR 4331"));
    }
    void hubKeepsCabledPortsSixAndSeven()
    {
        const char *v2 = R"({"version":2,"devices":[
            {"id":1,"kind":"hub","model":"Hub-PT","hostname":"H","x":0,"y":0,
             "interfaces":[{"name":"FastEthernet0","adminUp":true},{"name":"FastEthernet6","adminUp":true},{"name":"FastEthernet7","adminUp":true}]},
            {"id":2,"kind":"pc","model":"PC-PT","hostname":"P","x":0,"y":0,"interfaces":[{"name":"FastEthernet0","adminUp":true}]}],
          "links":[{"a":{"device":1,"interface":"FastEthernet6"},"b":{"device":2,"interface":"FastEthernet0"},"cable":"straight"}]})";
        Topology t;
        QStringList warnings;
        const Result r = fromJson(parse(v2), t, &warnings);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(warnings, QStringList());
        Device *hub = t.device(1);
        QCOMPARE(hub->moduleInSlot(6), QString("PT-REPEATER-NM-1CFE"));
        QVERIFY(named(hub, "FastEthernet6").link);
        QVERIFY(!hub->interface("FastEthernet7")); // unused: not fitted
        QCOMPARE(hub->interfaces().size(), size_t(7));
    }
    void migrationIsPure()
    {
        const char *v2 = R"({"version":2,"devices":[
            {"id":1,"kind":"router","model":"Router-Generic","hostname":"R","x":0,"y":0,"interfaces":[]}],"links":[]})";
        const QJsonObject before = parse(v2);
        QStringList warnings;
        const QJsonObject once = migrateToV3(before, &warnings);
        QCOMPARE(once["version"].toInt(), 3);
        QCOMPARE(once["devices"].toArray()[0].toObject()["model"].toString(), QString("Router-PT"));
        QCOMPARE(before["version"].toInt(), 2);
        QCOMPARE(QJsonDocument(migrateToV3(before, nullptr)).toJson(), QJsonDocument(once).toJson());
    }
    void exampleFileLoadsAndIsVersion3()
    {
        QFile file(QStringLiteral(NETSIM_SOURCE_DIR) + "/examples/three-routers.netsim.json");
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject json = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(json["version"].toInt(), 3);
        Topology t;
        QStringList warnings;
        const Result r = fromJson(json, t, &warnings);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(warnings, QStringList());
        QCOMPARE(t.devices().size(), size_t(7));
        QCOMPARE(t.links().size(), size_t(6));
        QCOMPARE(QJsonDocument(toJson(t)).toJson(), QJsonDocument(QJsonObject{
            {"version", 3}, {"devices", json["devices"]}, {"links", json["links"]}}).toJson());
    }
    void loadErrors_data()
    {
        QTest::addColumn<QJsonObject>("json");
        QTest::addColumn<QString>("error");

        ThreeRouterLab l;
        const QJsonObject good = toJson(l.t);
        QTest::newRow("empty") << QJsonObject() << "Not a network file";

        QJsonObject version = good;
        version["version"] = 99;
        QTest::newRow("version") << version << "Unsupported file version";

        QJsonObject dup = good;
        QJsonArray devices = good["devices"].toArray();
        devices.append(devices[0]);
        dup["devices"] = devices;
        QTest::newRow("duplicate id") << dup << "Duplicate device id 1";

        QJsonObject badLink = good;
        QJsonArray links = good["links"].toArray();
        QJsonObject link = links[0].toObject();
        QJsonObject a = link["a"].toObject();
        a["interface"] = "Serial9/9";
        link["a"] = a;
        links[0] = link;
        badLink["links"] = links;
        QTest::newRow("bad link") << badLink << "Link refers to unknown device or interface";

        QJsonObject doubleLink = good;
        QJsonArray links2 = good["links"].toArray();
        links2.append(links2[0]);
        doubleLink["links"] = links2;
        QTest::newRow("port used twice") << doubleLink << "Link refers to unknown device or interface";

        QJsonObject badAddr = good;
        QJsonArray devs = good["devices"].toArray();
        QJsonObject pc = devs[0].toObject();
        QJsonArray ifs = pc["interfaces"].toArray();
        QJsonObject nic = ifs[0].toObject();
        nic["address"] = "10.0.1.999";
        ifs[0] = nic;
        pc["interfaces"] = ifs;
        devs[0] = pc;
        badAddr["devices"] = devs;
        QTest::newRow("bad address") << badAddr << "Invalid address in device PC1";

        QJsonObject badKind = good;
        QJsonArray devs2 = good["devices"].toArray();
        QJsonObject d0 = devs2[0].toObject();
        d0["kind"] = "toaster";
        devs2[0] = d0;
        badKind["devices"] = devs2;
        QTest::newRow("bad kind") << badKind << "Not a network file";

        QJsonObject wrongTypes;
        wrongTypes["version"] = 1;
        wrongTypes["devices"] = "nope";
        wrongTypes["links"] = 3;
        QTest::newRow("wrong types") << wrongTypes << "Not a network file";
    }
    void loadErrors()
    {
        QFETCH(QJsonObject, json);
        QFETCH(QString, error);
        Topology target;
        addPc(target, "192.168.0.5", 24);
        addSwitch(target);
        cable(target, target.devices()[0].get(), target.devices()[1].get());
        const Result r = fromJson(json, target);
        QVERIFY(!r.ok);
        QCOMPARE(r.error, error);
        QCOMPARE(target.devices().size(), size_t(2));
        QCOMPARE(target.links().size(), size_t(1));
        QCOMPARE(target.devices()[0]->interfaces()[0]->address, ip("192.168.0.5"));
    }
    void healthyTopologyHasNoDiagnostics()
    {
        ThreeRouterLab l;
        QCOMPARE(messages(l.t), QStringList());
    }
    void gatewayDiagnostics()
    {
        Topology t;
        Pc *pc = addPc(t, "10.0.1.10", 24, "10.0.2.1");
        Router *r = addRouter(t);
        configure(r, 0, "10.0.1.1", 24);
        t.connect(pc->nic(), port(r, 0));
        QCOMPARE(messages(t), QStringList({"Gateway 10.0.2.1 is outside the PC's subnet 10.0.1.0/24"}));
        pc->setGateway(ip("10.0.1.254"));
        QCOMPARE(messages(t), QStringList({"Gateway 10.0.1.254 does not match any connected router interface"}));
        pc->setGateway(ip("10.0.1.1"));
        QCOMPARE(messages(t), QStringList());
    }
    void gatewayThroughSwitch()
    {
        Topology t;
        Pc *pc = addPc(t, "10.0.1.10", 24, "10.0.1.1");
        Switch *s1 = addSwitch(t);
        Switch *s2 = addSwitch(t);
        Router *r = addRouter(t);
        configure(r, 0, "10.0.1.1", 24);
        cable(t, pc, s1);
        cable(t, s1, s2);
        t.connect(*s2->firstFreeInterface(), port(r, 0));
        QCOMPARE(messages(t), QStringList());
    }
    void duplicateAddress()
    {
        Topology t;
        Pc *a = addPc(t, "10.0.0.5", 24);
        Pc *b = addPc(t, "10.0.0.5", 24);
        Switch *sw = addSwitch(t);
        cable(t, a, sw);
        cable(t, b, sw);
        QCOMPARE(messages(t), QStringList({"Duplicate IP address 10.0.0.5 (also on PC2)",
                                           "Duplicate IP address 10.0.0.5 (also on PC1)"}));
    }
    void adminDownAndSubnetMismatch()
    {
        Topology t;
        Pc *pc = addPc(t, "10.0.5.10", 24);
        Router *r = addRouter(t);
        r->setInterfaceAddress(port(r, 0), ip("10.0.1.1"), 24);
        t.connect(pc->nic(), port(r, 0));
        QCOMPARE(messages(t), QStringList({"No default gateway: PC1 can only reach its own subnet 10.0.5.0/24",
                                           "GigabitEthernet0/0 is cabled but administratively down",
                                           "FastEthernet0 (10.0.5.0/24) and Router1 GigabitEthernet0/0 (10.0.1.0/24) are in different subnets"}));
    }
    void switchingLoop()
    {
        Topology t;
        Switch *s1 = addSwitch(t);
        Switch *s2 = addSwitch(t);
        cable(t, s1, s2);
        QCOMPARE(messages(t), QStringList());
        cable(t, s1, s2);
        QCOMPARE(messages(t), QStringList({"Switching loop: Switch1 and Switch2 are connected in a ring"}));
        QCOMPARE(t.diagnostics()[0].deviceId, s1->id());
    }

    // ---- placeholders: what NetSim keeps but does not simulate yet ----
    void placeholderCablesJoinAnyPorts()
    {
        PlaceholderLab l;
        QCOMPARE(l.cloud->kind(), DeviceKind::Placeholder);
        QCOMPARE(l.cloud->ptType, QString("Cloud"));
        QCOMPARE(l.cloud->ptModel, QString("Cloud-PT"));
        QCOMPARE(l.cloud->name, QString("Cloud1"));
        QCOMPARE(l.cloud->interfaces().size(), size_t(2));
        Interface &ethernet = *l.cloud->interface("Ethernet6");
        QCOMPARE(ethernet.media, PortMedia::Other);
        QCOMPARE(ethernet.ptType, QString("eCopperFastEthernet"));
        QCOMPARE(l.console->media, PortMedia::Other);
        QCOMPARE(l.console->ptType, QString("eConsole"));
        QCOMPARE(l.console->slot, -1);
        QCOMPARE(l.r->interfaces().back().get(), l.console);

        // Ordinary cables and the automatic port choice leave such ports alone.
        QVERIFY(!autoCable(ethernet, *l.console));
        QVERIFY(!l.t.connect(*l.cloud->interface("Console"), *l.console).ok);
        QVERIFY(!l.t.connect(*l.cloud->interface("Console"), *l.console, CableType::Placeholder).ok);
        QVERIFY(!l.t.connect(ethernet, port(l.r, 0)).ok);
        QVERIFY(!l.t.freePortPair(*l.cloud, *l.r, std::nullopt));
        Router *r2 = addRouter(l.t);
        Interface &console2 = r2->addOtherPort("Console", "eConsole");
        const auto pair = l.t.freePortPair(*l.r, *r2, std::nullopt);
        QVERIFY(pair && pair->first->media == PortMedia::Copper);
        QVERIFY(!l.t.connect(*l.console, console2).ok);

        QVERIFY(l.t.connectPlaceholder(*l.cloud->interface("Console"), *l.console, "eConsole", "eRollOver").ok);
        const Link *link = l.console->link;
        QVERIFY(link);
        QCOMPARE(link->type, CableType::Placeholder);
        QCOMPARE(link->ptMedium, QString("eConsole"));
        QCOMPARE(link->ptCableType, QString("eRollOver"));
        QVERIFY(link->compatible());
        // Any media at either end, but each port takes one cable and a device never cables itself.
        QVERIFY(l.t.connectPlaceholder(ethernet, port(l.r, 0), "eCopper", "eStraightThrough").ok);
        QCOMPARE(port(l.r, 0).link->type, CableType::Placeholder);
        QVERIFY(!l.t.connectPlaceholder(console2, *l.console, "eConsole", "eRollOver").ok);
        QVERIFY(!l.t.connectPlaceholder(port(l.r, 1), *l.console, "eConsole", "eRollOver").ok);
        // Its cable cannot be swapped for one NetSim simulates.
        QVERIFY(!l.t.setLinkCable(link->id, std::nullopt).ok);
        QVERIFY(!l.t.setLinkCable(link->id, CableType::CopperStraight).ok);
        QCOMPARE(link->type, CableType::Placeholder);
        QCOMPARE(cableTypeName(CableType::Placeholder), QString("placeholder"));
        QVERIFY(!cableTypeFromName("placeholder")); // not a cable anyone can choose
    }
    void noFramesCrossPlaceholderCables()
    {
        PlaceholderLab l;
        configure(l.r, 0, "10.0.0.1", 24);
        QVERIFY(l.t.connectPlaceholder(*l.cloud->interface("Ethernet6"), port(l.r, 0), "eCopper", "eStraightThrough").ok);
        PingProcess ping(ipHostOf(*l.r), ip("10.0.0.2"), 2);
        int received = -1;
        ping.onFinished = [&](int, int r, Time, Time, Time) { received = r; };
        ping.start();
        QVERIFY(l.t.sim().runUntilIdle());
        QCOMPARE(received, 0);
        QVERIFY(hasDrop(l.t, "not simulated yet"));
        for (const TraceEntry &e : l.t.sim().traceLog())
            QVERIFY2(e.deviceId != l.cloud->id(), "a frame reached the placeholder");
        // Nothing to hint at: no wrong cable, no missing gateway behind a placeholder.
        Pc *pc = addPc(l.t, "10.0.9.10", 24, "10.0.9.1");
        Pc *lone = addPc(l.t, "10.0.8.10", 24);
        l.cloud->addPort("Ethernet7", "eCopperFastEthernet");
        l.cloud->addPort("Ethernet8", "eCopperFastEthernet");
        QVERIFY(l.t.connectPlaceholder(pc->nic(), *l.cloud->interface("Ethernet7"), "eCopper", "eStraightThrough").ok);
        QVERIFY(l.t.connectPlaceholder(lone->nic(), *l.cloud->interface("Ethernet8"), "eCopper", "eStraightThrough").ok);
        QVERIFY(l.t.connectPlaceholder(*l.cloud->interface("Console"), *l.console, "eConsole", "eRollOver").ok);
        QCOMPARE(messages(l.t), QStringList());
        QVERIFY(l.t.broadcastDomain(pc->nic()).empty());
    }
    void placeholderIsRenamedMovedAndDeleted()
    {
        PlaceholderLab l;
        QVERIFY(l.t.connectPlaceholder(*l.cloud->interface("Console"), *l.console, "eConsole", "eRollOver").ok);
        QVERIFY(l.t.connectPlaceholder(*l.cloud->interface("Ethernet6"), port(l.r, 0), "eCopper", "eStraightThrough").ok);
        l.cloud->name = "ISP";
        l.cloud->x = 40;
        l.cloud->y = 50;
        QCOMPARE(l.t.devices().back()->name, QString("ISP"));
        l.t.removeDevice(l.cloud->id());
        QCOMPARE(l.t.devices().size(), size_t(1));
        QVERIFY(l.t.links().empty());
        QVERIFY(!l.console->link);
        QVERIFY(!port(l.r, 0).link);
        // The next one with that id is created when a file asks for it.
        PlaceholderDevice *again = l.t.addPlaceholder("IoT", "SBC-PT", 7);
        QVERIFY(again);
        QCOMPARE(again->id(), 7);
        QVERIFY(!l.t.addPlaceholder("IoT", "SBC-PT", 7));
    }
    void explicitSwitchportLinesRoundTrip()
    {
        Topology t;
        auto *mls = static_cast<MultilayerSwitch *>(t.addDevice(*findModel("3560-24PS")));
        mls->setTrunk(port(mls, 0), true);
        port(mls, 0).modeExplicit = true;
        port(mls, 0).trunkEncapsulation = true;
        port(mls, 1).modeExplicit = true; // "switchport mode access"
        const QJsonObject saved = toJson(t);
        const QJsonArray interfaces = saved["devices"].toArray()[0].toObject()["interfaces"].toArray();
        QVERIFY(!interfaces[2].toObject().contains("modeExplicit")); // only when set
        QVERIFY(!interfaces[2].toObject().contains("trunkEncapsulation"));
        Topology loaded;
        QVERIFY(fromJson(saved, loaded).ok);
        QCOMPARE(QJsonDocument(toJson(loaded)).toJson(), QJsonDocument(saved).toJson());
        Device *again = loaded.devices()[0].get();
        QVERIFY(port(again, 0).modeExplicit);
        QVERIFY(port(again, 0).trunkEncapsulation);
        QCOMPARE(port(again, 0).mode, SwitchportMode::Trunk);
        QVERIFY(port(again, 1).modeExplicit);
        QVERIFY(!port(again, 1).trunkEncapsulation);
        QVERIFY(!port(again, 2).modeExplicit);
    }
    void placeholdersAndUnknownConfigRoundTrip()
    {
        PlaceholderLab l;
        QVERIFY(l.t.connectPlaceholder(*l.cloud->interface("Console"), *l.console, "eConsole", "eRollOver").ok);
        QVERIFY(l.t.connectPlaceholder(*l.cloud->interface("Ethernet6"), port(l.r, 0), "eCopper", "eStraightThrough").ok);
        l.cloud->name = "ISP";
        l.cloud->x = 40;
        l.cloud->extraConfig = {"some cloud setting"};
        l.cloud->interface("Ethernet6")->extraConfig = {" frame-relay 101"};
        l.r->extraConfig = {"ip nat inside source list 1 interface GigabitEthernet0/1 overload", "interface Vlan1",
                            " no ip address", " shutdown", "!", "router ospf 1", " network 10.0.0.0 0.0.0.255 area 0"};
        port(l.r, 0).extraConfig = {" ip nat inside", " ip ospf cost 5"};
        l.console->extraConfig = {" kept as is"};
        // A port of a module NetSim does not simulate stays tied to its slot.
        l.r->addOtherPort("FastEthernet0/1/0", "eCopperFastEthernet", 1).extraConfig = {" switchport mode access"};
        l.r->unsimulatedModules.insert(1, "HWIC-4ESW"); // the module those ports belong to
        const QJsonObject saved = toJson(l.t);
        const QJsonObject savedCloud = saved["devices"].toArray()[1].toObject();
        QCOMPARE(savedCloud["kind"].toString(), QString("placeholder"));

        Topology loaded;
        QVERIFY(fromJson(saved, loaded).ok);
        QCOMPARE(QJsonDocument(toJson(loaded)).toJson(), QJsonDocument(saved).toJson());
        auto *cloud = dynamic_cast<PlaceholderDevice *>(loaded.device(l.cloud->id()));
        QVERIFY(cloud);
        QCOMPARE(cloud->ptType, QString("Cloud"));
        QCOMPARE(cloud->ptModel, QString("Cloud-PT"));
        QCOMPARE(cloud->name, QString("ISP"));
        QCOMPARE(cloud->x, 40.0);
        QCOMPARE(cloud->extraConfig, QStringList({"some cloud setting"}));
        QCOMPARE(cloud->interfaces().size(), size_t(2));
        QCOMPARE(cloud->interfaces()[0]->name, QString("Ethernet6"));
        QCOMPARE(cloud->interfaces()[0]->ptType, QString("eCopperFastEthernet"));
        QCOMPARE(cloud->interfaces()[0]->extraConfig, QStringList({" frame-relay 101"}));
        QCOMPARE(cloud->interfaces()[1]->ptType, QString("eConsole"));
        Device *router = loaded.device(l.r->id());
        QCOMPARE(router->extraConfig, l.r->extraConfig);
        QCOMPARE(router->interface("GigabitEthernet0/0")->extraConfig, QStringList({" ip nat inside", " ip ospf cost 5"}));
        Interface *console = router->interface("Console");
        QVERIFY(console);
        QCOMPARE(console->media, PortMedia::Other);
        QCOMPARE(console->ptType, QString("eConsole"));
        QCOMPARE(console->extraConfig, QStringList({" kept as is"}));
        QCOMPARE(console->slot, -1);
        Interface *esw = router->interface("FastEthernet0/1/0");
        QVERIFY(esw);
        QCOMPARE(esw->media, PortMedia::Other);
        QCOMPARE(esw->slot, 1);
        QCOMPARE(router->unsimulatedModule(1), QString("HWIC-4ESW"));
        QVERIFY(!loaded.setModule(*router, 1, "HWIC-2T").ok);
        QCOMPARE(esw->extraConfig, QStringList({" switchport mode access"}));
        QVERIFY(console->link);
        QCOMPARE(console->link->type, CableType::Placeholder);
        QCOMPARE(console->link->ptMedium, QString("eConsole"));
        QCOMPARE(console->link->ptCableType, QString("eRollOver"));
        QCOMPARE(console->peer(), cloud->interface("Console"));
        const Link *ethernet = router->interface("GigabitEthernet0/0")->link;
        QVERIFY(ethernet);
        QCOMPARE(ethernet->ptMedium, QString("eCopper"));
        QCOMPARE(ethernet->ptCableType, QString("eStraightThrough"));
        QCOMPARE(loaded.links().size(), size_t(2));
    }
    void otherPortEntryWithParentIsNoPhysicalPort()
    {
        PlaceholderLab l;
        QJsonObject saved = toJson(l.t);
        QJsonArray devices = saved["devices"].toArray();
        QJsonObject router = devices[0].toObject();
        QJsonArray interfaces = router["interfaces"].toArray();
        interfaces.append(QJsonObject{{"name", "Console.1"}, {"adminUp", true}, {"media", "other"},
                                      {"ptType", "eConsole"}, {"parent", "Console"}, {"dot1q", 10}});
        router["interfaces"] = interfaces;
        devices[0] = router;
        saved["devices"] = devices;
        Topology loaded;
        QVERIFY(!fromJson(saved, loaded).ok); // a subinterface of a port NetSim does not simulate cannot exist
        QVERIFY(loaded.devices().empty());
        QVERIFY(!l.t.addDevice(DeviceKind::Placeholder)); // placeholders come from addPlaceholder only
    }
};

QTEST_APPLESS_MAIN(TestSerializer)
#include "tst_serializer.moc"
