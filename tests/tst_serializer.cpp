#include "testutil.h"

#include "core/serializer.h"

#include <QJsonArray>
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
        l.pc1->hostname = "Alice";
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
        QCOMPARE(loaded.device(l.pc1->id())->hostname, QString("Alice"));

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
