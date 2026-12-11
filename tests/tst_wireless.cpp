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
static int pings(Topology &t, Device *from, const char *target)
{
    PingProcess ping(ipHostOf(*from), ip(target), 4);
    int received = -1;
    ping.onFinished = [&](int, int r, Time, Time, Time) { received = r; };
    ping.start();
    t.sim().runUntilIdle();
    return received;
}
// A laptop with a wireless card at (x, y).
static Pc *wirelessLaptop(Topology &t, double x, double y, const char *address, const QString &ssid, const QString &key = {})
{
    Pc *laptop = static_cast<Pc *>(t.addDevice(*findModel("Laptop-PT"), x, y));
    // Not inside Q_ASSERT: release builds compile that away, and the card with it.
    [[maybe_unused]] const bool fitted = t.setModule(*laptop, 0, "PT-LAPTOP-NM-1W").ok;
    Q_ASSERT(fitted);
    laptop->setDhcpEnabled(false); // the fresh card is on DHCP: "Static", as in Packet Tracer's IP Configuration
    laptop->setAddress(ip(address), 24);
    laptop->nic().ssid = ssid;
    laptop->nic().wirelessKey = key;
    t.notifyChanged();
    return laptop;
}
static AccessPoint *accessPoint(Topology &t, double x, double y)
{
    return static_cast<AccessPoint *>(t.addDevice(*findModel("AccessPoint-PT"), x, y));
}

class TestWireless : public QObject {
    Q_OBJECT
private slots:
    void networkCardIsSwappable()
    {
        Topology t;
        Pc *pc = addPc(t, "10.0.0.1", 24);
        QCOMPARE(pc->interfaces().size(), size_t(1));
        QCOMPARE(pc->nic().name, QString("FastEthernet0"));
        QVERIFY(pc->nic().adminUp);
        QCOMPARE(pc->moduleInSlot(0), QString("PT-HOST-NM-1CFE"));
        QVERIFY(t.setModule(*pc, 0, "PT-HOST-NM-1W").ok);
        QCOMPARE(pc->nic().name, QString("Wireless0"));
        QCOMPARE(pc->nic().media, PortMedia::Wireless);
        QVERIFY(pc->nic().adminUp);
        QVERIFY(!pc->nic().hasAddress); // a new card starts unconfigured
        QVERIFY(pc->dhcpEnabled());      // and, being wireless, on DHCP, as in Packet Tracer
        QCOMPARE(t.setModule(*pc, 0, "").error, QString("This slot cannot be left empty"));
        QCOMPARE(pc->interfaces().size(), size_t(1));
        QVERIFY(!t.setModule(*pc, 0, "HWIC-2T").ok);
        QVERIFY(t.setModule(*pc, 0, "PT-HOST-NM-1CFE").ok);
        QCOMPARE(pc->nic().media, PortMedia::Copper);
    }
    // A fresh wireless card holds what Packet Tracer's own templates hold for every computer's card
    // (WIRELESS_CLIENT in End Devices.pkt, modules.pkt, missing_devices.pkt): SSID "Default", open.
    // Its access point's are the same, so the two find each other without any setting.
    void freshWirelessCardHoldsPacketTracerDefaults()
    {
        Topology t;
        AccessPoint *ap = accessPoint(t, 0, 0);
        QCOMPARE(ap->ssid, QString("Default"));
        QCOMPARE(ap->wirelessKey, QString());
        Pc *laptop = static_cast<Pc *>(t.addDevice(*findModel("Laptop-PT"), 100, 0));
        QVERIFY(t.setModule(*laptop, 0, "PT-LAPTOP-NM-1W").ok);
        QCOMPARE(laptop->nic().ssid, QString("Default"));
        QCOMPARE(laptop->nic().wirelessKey, QString());
        QVERIFY(laptop->nic().link);
        QCOMPARE(laptop->nic().peer()->device, static_cast<Device *>(ap));
        Pc *pc = addPc(t, "10.0.0.1", 24);
        QVERIFY(t.setModule(*pc, 0, "PT-HOST-NM-1W").ok);
        QCOMPARE(pc->nic().ssid, QString("Default"));
        // Wired ports have no network name.
        QVERIFY(t.setModule(*laptop, 0, "PT-LAPTOP-NM-1CFE").ok);
        QCOMPARE(laptop->nic().ssid, QString());
    }
    // A fresh wireless card starts on DHCP, as in Packet Tracer (its own laptop with this card,
    // missing_devices.pkt "Laptop0", and its re-save of NetSim's static one at stop 4). Associated
    // with an access point but with no DHCP server, it ends up on a 169.254.x.x address.
    void freshWirelessCardStartsOnDhcp()
    {
        Topology t;
        accessPoint(t, 0, 0);
        Pc *laptop = static_cast<Pc *>(t.addDevice(*findModel("Laptop-PT"), 100, 0));
        QVERIFY(!laptop->dhcpEnabled()); // the wired card stays static
        QVERIFY(t.setModule(*laptop, 0, "PT-LAPTOP-NM-1W").ok);
        QVERIFY(laptop->dhcpEnabled());
        QVERIFY(laptop->nic().link); // "Default", like the access point
        QVERIFY(t.sim().runUntilIdle());
        QCOMPARE(laptop->dhcp().state(), DhcpClient::Failed);
        QVERIFY(laptop->nic().hasAddress);
        QCOMPARE(laptop->nic().address.value() >> 16, quint32(0xA9FE)); // 169.254.x.x
        QCOMPARE(laptop->nic().prefix, 16);

        // Static, then a new wireless card: on DHCP again (a fresh card has no address).
        laptop->setDhcpEnabled(false);
        QVERIFY(laptop->setAddress(ip("10.0.0.2"), 24).ok);
        QVERIFY(t.setModule(*laptop, 0, "PT-LAPTOP-NM-1CFE").ok);
        QVERIFY(!laptop->dhcpEnabled());
        QVERIFY(t.setModule(*laptop, 0, "PT-LAPTOP-NM-1W").ok);
        QVERIFY(laptop->dhcpEnabled());
    }
    // A wireless port that is not associated with an access point has no address and sends no DHCP
    // request, as in Packet Tracer 9.0.1: its laptop with a fresh wireless card and no access point
    // shows no address (stop 4 re-check; its save keeps the port's IP empty, as on every wireless
    // host without an access point in the library files). Once associated it asks for one.
    void wirelessPortWithoutAccessPointGetsNoAddress()
    {
        Topology t;
        Pc *laptop = static_cast<Pc *>(t.addDevice(*findModel("Laptop-PT"), 100, 0));
        QVERIFY(t.setModule(*laptop, 0, "PT-LAPTOP-NM-1W").ok);
        QVERIFY(laptop->dhcpEnabled());
        const auto sentByLaptop = [&] {
            int n = 0;
            for (const TraceEntry &e : t.sim().traceLog())
                n += e.deviceId == laptop->id() ? 1 : 0;
            return n;
        };
        const auto unaddressed = [&] {
            QVERIFY(!laptop->nic().link);
            QVERIFY(!laptop->nic().isUp());
            QCOMPARE(laptop->dhcp().state(), DhcpClient::Idle);
            QVERIFY(!laptop->nic().hasAddress);
            QCOMPARE(sentByLaptop(), 0);
        };
        QCOMPARE(laptop->nic().ssid, QString("Default")); // a network name, but no access point
        QVERIFY(t.sim().runUntilIdle());
        unaddressed();
        if (QTest::currentTestFailed())
            return;

        // An access point offering it: associated, no DHCP server, so 169.254.x.x.
        AccessPoint *ap = accessPoint(t, 0, 0);
        t.notifyChanged();
        QVERIFY(laptop->nic().link);
        QVERIFY(t.sim().runUntilIdle());
        QCOMPARE(laptop->dhcp().state(), DhcpClient::Failed);
        QVERIFY(laptop->nic().hasAddress);
        QCOMPARE(laptop->nic().address.value() >> 16, quint32(0xA9FE));
        QVERIFY(sentByLaptop() > 0);

        // The access point gone: the address goes too.
        t.removeDevice(ap->id());
        QVERIFY(t.sim().runUntilIdle());
        QVERIFY(!laptop->nic().link);
        QCOMPARE(laptop->dhcp().state(), DhcpClient::Idle);
        QVERIFY(!laptop->nic().hasAddress);
    }
    void associatesBySsidKeyAndRange()
    {
        Topology t;
        AccessPoint *ap = accessPoint(t, 0, 0);
        QCOMPARE(ap->name, QString("AP1"));
        QCOMPARE(ap->ssid, QString("Default"));
        Pc *laptop = wirelessLaptop(t, 100, 0, "10.0.0.2", "Default");
        QVERIFY(laptop->nic().link);
        QCOMPARE(laptop->nic().peer()->device, static_cast<Device *>(ap));
        QCOMPARE(laptop->nic().link->type, CableType::Wireless);
        QVERIFY(laptop->nic().isUp());
        QCOMPARE(ap->clientCount(), 1);
        QCOMPARE(messages(t), QStringList());

        // Wrong network name
        laptop->nic().ssid = "Other";
        t.notifyChanged();
        QVERIFY(!laptop->nic().link);
        QCOMPARE(messages(t), QStringList({"No access point offering \"Other\" is in range (or the key differs)"}));
        laptop->nic().ssid = "";
        t.notifyChanged();
        QCOMPARE(messages(t), QStringList({"The wireless card has no SSID: enter the network name of an access point"}));
        laptop->nic().ssid = "Default";
        t.notifyChanged();
        QVERIFY(laptop->nic().link);

        // Key must match
        ap->setWireless("Default", "secret-key-1");
        QVERIFY(!laptop->nic().link);
        laptop->nic().wirelessKey = "secret-key-1";
        t.notifyChanged();
        QVERIFY(laptop->nic().link);

        // Out of range and back
        laptop->x = 251;
        t.positionsChanged();
        QVERIFY(!laptop->nic().link);
        QCOMPARE(ap->clientCount(), 0);
        laptop->x = 250;
        t.positionsChanged();
        QVERIFY(laptop->nic().link);
        ap->setRange(100);
        QVERIFY(!laptop->nic().link);
        ap->setRange(300);
        QVERIFY(laptop->nic().link);

        // Radio and card switches
        ap->setRadioEnabled(false);
        QVERIFY(!laptop->nic().link);
        ap->setRadioEnabled(true);
        laptop->setAdminUp(laptop->nic(), false);
        QVERIFY(!laptop->nic().link);
        laptop->setAdminUp(laptop->nic(), true);
        QVERIFY(laptop->nic().link);

        // Removing the access point drops the association without leaving dangling links.
        t.removeDevice(ap->id());
        QVERIFY(!laptop->nic().link);
        QVERIFY(t.links().empty());
    }
    void trafficThroughAccessPoint()
    {
        // laptop ))) AP --- switch --- router --- server
        Topology t;
        AccessPoint *ap = accessPoint(t, 0, 0);
        Switch *sw = addSwitch(t);
        Router *r = addRouter(t);
        Pc *server = addPc(t, "10.0.2.10", 24, "10.0.2.1");
        configure(r, 0, "10.0.1.1", 24);
        configure(r, 1, "10.0.2.1", 24);
        QVERIFY(t.connect(ap->wiredPort(), port(sw, 0)).ok);
        QCOMPARE(t.links()[0]->type, CableType::CopperStraight);
        QVERIFY(t.connect(port(sw, 1), port(r, 0)).ok);
        QVERIFY(t.connect(port(r, 1), server->nic()).ok);
        Pc *a = wirelessLaptop(t, 50, 0, "10.0.1.20", "Default");
        Pc *b = wirelessLaptop(t, -50, 0, "10.0.1.21", "Default");
        a->setGateway(ip("10.0.1.1"));

        QCOMPARE(pings(t, a, "10.0.1.21"), 4);  // laptop to laptop, relayed by the access point
        QCOMPARE(pings(t, a, "10.0.2.10"), 4);  // out through the wired network
        QCOMPARE(pings(t, server, "10.0.1.20"), 4);
        QVERIFY(ap->macTable().size() >= 2);
        QCOMPARE(messages(t), QStringList({"No default gateway: Laptop2 can only reach its own subnet 10.0.1.0/24"}));
        Q_UNUSED(b);

        // Walking out of range mid-conversation: pings fail, nothing crashes.
        PingProcess ping(ipHostOf(*a), ip("10.0.2.10"), 4, kProbeTimeout, kSec);
        int received = -1;
        int probes = 0;
        ping.onProbe = [&](const ProbeResult &) {
            if (++probes == 1) {
                a->x = 5000;
                t.positionsChanged();
            }
        };
        ping.onFinished = [&](int, int got, Time, Time, Time) { received = got; };
        ping.start();
        QVERIFY(t.sim().runUntilIdle());
        QCOMPARE(received, 1);
    }
    void swappingTheCardWhileAssociated()
    {
        Topology t;
        AccessPoint *ap = accessPoint(t, 0, 0);
        Pc *laptop = wirelessLaptop(t, 50, 0, "10.0.0.2", "Default");
        QCOMPARE(ap->clientCount(), 1);
        int notifications = 0;
        t.onChanged = [&] { ++notifications; };
        QVERIFY(t.setModule(*laptop, 0, "PT-LAPTOP-NM-1CFE").ok);
        QCOMPARE(notifications, 1);
        QCOMPARE(ap->clientCount(), 0);
        QVERIFY(t.links().empty());
        QCOMPARE(laptop->nic().media, PortMedia::Copper);
        QVERIFY(t.sim().runUntilIdle());
        // Back to wireless: a fresh card on "Default" joins again by itself, as in Packet Tracer.
        QVERIFY(t.setModule(*laptop, 0, "PT-LAPTOP-NM-1W").ok);
        QCOMPARE(ap->clientCount(), 1);
    }
    void nearestAccessPointAndRoaming()
    {
        Topology t;
        AccessPoint *left = accessPoint(t, 0, 0);
        AccessPoint *right = accessPoint(t, 400, 0);
        Pc *laptop = wirelessLaptop(t, 100, 0, "10.0.0.2", "Default");
        QCOMPARE(laptop->nic().peer()->device, static_cast<Device *>(left));
        laptop->x = 300;
        t.positionsChanged();
        QCOMPARE(laptop->nic().peer()->device, static_cast<Device *>(right));
        QCOMPARE(left->clientCount(), 0);
        QCOMPARE(right->clientCount(), 1);
        QCOMPARE(int(t.links().size()), 1);
    }
    void radioHasLimitedClients()
    {
        Topology t;
        AccessPoint *ap = accessPoint(t, 0, 0);
        std::vector<Pc *> laptops;
        for (int n = 0; n < 18; ++n)
            laptops.push_back(wirelessLaptop(t, 10 + n, 0, "10.0.0.2", "Default"));
        QCOMPARE(ap->clientCount(), 16);
        QVERIFY(!laptops[17]->nic().link);
        // A place frees up when someone leaves.
        t.removeDevice(laptops[0]->id());
        QCOMPARE(ap->clientCount(), 16);
        QVERIFY(laptops[16]->nic().link || laptops[17]->nic().link);
    }
    void wirelessPortsCannotBeCabled()
    {
        Topology t;
        AccessPoint *ap = accessPoint(t, 0, 0);
        Pc *laptop = wirelessLaptop(t, 5000, 0, "10.0.0.2", "Default");
        Pc *pc = addPc(t, "10.0.0.3", 24);
        QVERIFY(!t.connect(laptop->nic(), *ap->freeRadioPort()).ok);
        QVERIFY(t.connect(laptop->nic(), pc->nic()).error.startsWith("Wireless ports connect by themselves"));
        QString error;
        QVERIFY(!t.freePortPair(*laptop, *pc, std::nullopt, &error));
        QCOMPARE(error, QString("Laptop1 has no free port"));
        // The access point's wired port is found, its radio ports are not.
        const auto pair = t.freePortPair(*ap, *pc, std::nullopt);
        QVERIFY(pair.has_value());
        QCOMPARE(pair->first->name, QString("FastEthernet0"));
        QVERIFY(t.connect(*pair->first, *pair->second).ok);
        QVERIFY(!t.freePortPair(*ap, *laptop, std::nullopt));
    }
    void fileRoundTrip()
    {
        Topology t;
        AccessPoint *ap = accessPoint(t, 10, 20);
        ap->setWireless("Office", "0123456789");
        ap->setRange(180);
        Pc *laptop = wirelessLaptop(t, 60, 20, "10.0.0.2", "Office", "0123456789");
        Pc *far = wirelessLaptop(t, 900, 20, "10.0.0.3", "Office", "0123456789");
        QVERIFY(laptop->nic().link);
        QVERIFY(!far->nic().link);

        const QJsonObject saved = toJson(t);
        QCOMPARE(saved["links"].toArray().size(), 0); // associations are not stored
        Topology loaded;
        const Result r = fromJson(saved, loaded);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(QJsonDocument(toJson(loaded)).toJson(), QJsonDocument(saved).toJson());
        auto *loadedAp = static_cast<AccessPoint *>(loaded.device(ap->id()));
        QCOMPARE(loadedAp->ssid, QString("Office"));
        QCOMPARE(loadedAp->range, 180.0);
        Pc *loadedLaptop = static_cast<Pc *>(loaded.device(laptop->id()));
        QCOMPARE(loadedLaptop->nic().media, PortMedia::Wireless);
        QCOMPARE(loadedLaptop->nic().address, ip("10.0.0.2"));
        QVERIFY(loadedLaptop->nic().link); // re-associated after loading
        QCOMPARE(loadedAp->clientCount(), 1);
    }
};

QTEST_APPLESS_MAIN(TestWireless)
#include "tst_wireless.moc"
