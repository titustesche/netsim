#include "testutil.h"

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
};

QTEST_APPLESS_MAIN(TestSerializer)
#include "tst_serializer.moc"
