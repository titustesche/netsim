#include "testutil.h"

#include "core/multilayerswitch.h"
#include "core/pktimport.h"
#include "core/ptcatalog.h"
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

static QStringList offered(const char *model, int slotIndex)
{
    QStringList ids;
    for (const ModuleSpec *module : modulesFor(*findModel(model), slotIndex))
        ids << module->id;
    ids.sort();
    return ids;
}
// What the UI offers: only modules the template library holds.
static QStringList offeredNow(const char *model, int slotIndex)
{
    QStringList ids;
    for (const ModuleSpec *module : offeredModulesFor(*findModel(model), slotIndex))
        ids << module->id;
    ids.sort();
    return ids;
}

// An IE-9320 as a sample author saved it: the power supply in slot 0, GLC-TEs in the SFP slots at
// indexes 4, 6 and 7, then its 28 built-in ports.
static QByteArray ie9320WithGlcTes()
{
    QString slotTree;
    const DeviceModel &model = *findModel("IE-9320");
    for (int i = 0; i < model.slotCount(); ++i) {
        const QString type = model.moduleSlots[size_t(i)].ptType;
        const QString fitted = i == 0 ? "9320-AC-POWER-SUPPLY" : (i == 4 || i == 6 || i == 7) ? "GLC-TE" : "";
        slotTree += fitted.isEmpty() ? QString("<SLOT><TYPE>%1</TYPE></SLOT>").arg(type)
                                  : QString("<SLOT><TYPE>%1</TYPE><MODULE><TYPE>%1</TYPE><MODEL>%2</MODEL></MODULE></SLOT>")
                                        .arg(type, fitted);
    }
    QString ports;
    for (int i = 0; i < 28; ++i)
        ports += "<PORT><TYPE>eCopperGigabitEthernet</TYPE><POWER>true</POWER></PORT>";
    return QString("<PACKETTRACER5><VERSION>9.0.1.0858</VERSION><NETWORK><DEVICES><DEVICE><ENGINE>"
                   "<TYPE customModel=\"\" model=\"IE-9320\">MultiLayerSwitch</TYPE><NAME translate=\"true\">Switch0</NAME>"
                   "<SAVE_REF_ID>save-ref-id:1</SAVE_REF_ID><MODULE><TYPE>eNonRemovableModule</TYPE><MODEL></MODEL>%1%2</MODULE>"
                   "</ENGINE><WORKSPACE><LOGICAL><X>100</X><Y>100</Y></LOGICAL></WORKSPACE></DEVICE></DEVICES><LINKS></LINKS>"
                   "</NETWORK></PACKETTRACER5>")
        .arg(slotTree, ports)
        .toUtf8();
}

class TestCatalog : public QObject {
    Q_OBJECT
private slots:
    void oneToOneWithPacketTracer()
    {
        QVERIFY(!findModel("Router-Generic"));
        QVERIFY(!findModule("NIC-FE"));
        QCOMPARE(findModel("1841")->kind, DeviceKind::Router);
        QCOMPARE(defaultModel(DeviceKind::Router)->id, QString("2911"));
        QCOMPARE(findModel("Laptop-PT")->kind, DeviceKind::Pc);
        QCOMPARE(findModel("Server-PT")->ptType, QString("Server"));

        // Every model and module is Packet Tracer's.
        for (const DeviceModel &m : deviceModels()) {
            const PtModelLayout *layout = findPtModel(m.id);
            QVERIFY2(layout, qPrintable(m.id));
            QCOMPARE(m.ptType, layout->ptType);
            QCOMPARE(m.slotCount(), int(layout->moduleSlots.size()));
        }
        for (const ModuleSpec &module : moduleSpecs())
            QVERIFY2(findPtModule(module.id), qPrintable(module.id));
        // Every model of a family NetSim simulates is offered when Packet Tracer's names and
        // types for its ports are known (IE-2000: four port types no file shows).
        const QStringList families{"Router", "Switch", "MultiLayerSwitch", "Pc", "Laptop", "Server", "Hub", "AccessPoint"};
        for (const PtModelLayout &layout : ptModelLayouts()) {
            bool typesKnown = true;
            for (const PtPortLayout &port : layout.builtIn)
                typesKnown = typesKnown && !port.ptType.isEmpty();
            const bool expected = families.contains(layout.ptType)
                && ((layout.namesComplete && typesKnown) || layout.id == "AccessPoint-PT");
            QVERIFY2(bool(findModel(layout.id)) == expected, qPrintable(layout.id));
        }

        Topology t;
        Device *pc = add(t, "PC-PT");
        QCOMPARE(portNames(pc), QStringList({"Fa0"}));
        QCOMPARE(pc->moduleInSlot(0), QString("PT-HOST-NM-1CFE"));
        QCOMPARE(add(t, "Laptop-PT")->moduleInSlot(0), QString("PT-LAPTOP-NM-1CFE"));
        Device *server = add(t, "Server-PT");
        QCOMPARE(server->moduleInSlot(1), QString()); // its second card slot starts empty
        QCOMPARE(portNames(add(t, "Hub-PT")), QStringList({"Fa0", "Fa1", "Fa2", "Fa3", "Fa4", "Fa5"}));
        QCOMPARE(portNames(add(t, "Router-PT")), QStringList({"Fa0/0", "Fa1/0", "Se2/0", "Se3/0", "Fa4/0", "Fa5/0"}));

        Device *r = add(t, "1841");
        QVERIFY(t.setModule(*r, 1, "WIC-2T").ok); // slot index 1 is labelled 0/1
        QVERIFY(r->interface("Serial0/1/0"));
        QVERIFY(r->interface("Serial0/1/1"));
        QCOMPARE(named(r, "Serial0/1/0").media, PortMedia::Serial);
    }
    void moduleOffers()
    {
        QCOMPARE(offered("2911", 0), QStringList({"HWIC-1GE-SFP", "HWIC-2T"}));
        QCOMPARE(offered("1941", 1), QStringList({"HWIC-1GE-SFP", "HWIC-2T"}));
        // HWIC-4ESW: EtherSwitch ports, which NetSim would make routed ports.
        QCOMPARE(offered("1841", 0), QStringList({"HWIC-2T", "WIC-1ENET", "WIC-1T", "WIC-2T"}));
        QVERIFY(!findModule("HWIC-4ESW"));
        QCOMPARE(offered("2811", 0), QStringList({"WIC-2T"})); // HWIC-AP-AG-B: a radio NetSim does not simulate
        QCOMPARE(offered("2811", 4), QStringList({"NM-2E2W", "NM-4A/S"}));
        QCOMPARE(offered("ISR4331", 0), QStringList()); // SFP slots are not offered
        QCOMPARE(offered("ISR4331", 2), QStringList({"NIM-2T"}));
        QCOMPARE(offered("PC-PT", 0), QStringList({"PT-HOST-NM-1CFE", "PT-HOST-NM-1CGE", "PT-HOST-NM-1W"}));
        QCOMPARE(offered("Server-PT", 0), QStringList({"PT-HOST-NM-1CFE", "PT-HOST-NM-1CGE", "PT-HOST-NM-1W"}));
        // A computer uses one network card: its second slot stays, but offers nothing.
        QCOMPARE(findModel("Server-PT")->slotCount(), 2);
        QCOMPARE(offered("Server-PT", 1), QStringList());
        QCOMPARE(offered("Laptop-PT", 0), QStringList({"PT-LAPTOP-NM-1CFE", "PT-LAPTOP-NM-1W"}));
        QCOMPARE(offered("AccessPoint-PT", 0), QStringList());
        QCOMPARE(offered("PT8200", 2), QStringList({"NIM-2T"}));

        const ModuleSpec *wic = findModule("WIC-2T");
        QCOMPARE(wic->ptType, QString("eInterfaceCard"));
        QCOMPARE(wic->ports[0].ptType, QString("eSmartSerial"));
        QCOMPARE(findModule("HWIC-1GE-SFP")->ports[0].ptType, QString("eFiberGigabitEthernet"));
        QCOMPARE(findModule("PT-HOST-NM-1W")->ports[0].name, QString("Wireless%1"));

        Topology t;
        Device *r = add(t, "2911");
        QVERIFY(!t.setModule(*r, 0, "WIC-2T").ok); // fits the slot, but not seen in a 2911
        QVERIFY(!t.setModule(*r, 0, "HWIC-AP-AG-B").ok);
        QCOMPARE(t.setModule(*r, 4, "HWIC-2T").error, QString("2911 has no slot 4"));
        Device *pc = add(t, "PC-PT");
        QVERIFY(t.setModule(*pc, 0, "PT-HOST-NM-1W").ok);
        QCOMPARE(portNames(pc), QStringList({"Wl0"}));
        QCOMPARE(pc->interfaces().front()->media, PortMedia::Wireless);
        Device *server = add(t, "Server-PT");
        QVERIFY(!t.setModule(*server, 1, "PT-HOST-NM-1CGE").ok);
        QVERIFY(t.setModule(*server, 0, "PT-HOST-NM-1CGE").ok);
        QVERIFY(!t.setModule(*server, 0, "").ok);
    }
    void followsTheLibrary()
    {
        Topology t;
        // Defaults are the template devices' modules; port-less ones are fitted but never offered.
        Device *mls = add(t, "3650-24PS");
        QCOMPARE(mls->moduleInSlot(4), QString("AC-POWER-SUPPLY"));
        QCOMPARE(mls->moduleInSlot(5), QString("POWER-COVER-PLATE"));
        QCOMPARE(offered("3650-24PS", 4), QStringList());
        Device *ie = add(t, "IE-9320");
        QCOMPARE(ie->moduleInSlot(0), QString("9320-AC-POWER-SUPPLY"));
        for (int slot = 0; slot < ie->model().slotCount(); ++slot)
            QVERIFY2(ie->moduleInSlot(slot) != "GLC-TE", qPrintable(QString::number(slot)));
        QCOMPARE(offered("IE-9320", 0), QStringList());

        // GLC-TE still fits an IE-9320, as a sample fitted it, though no SFP module is offered.
        const DeviceModel &ieModel = *findModel("IE-9320");
        QVERIFY(findModule("GLC-TE"));
        QVERIFY(moduleFits(ieModel, 4, *findModule("GLC-TE")));
        QCOMPARE(offered("IE-9320", 4), QStringList());
        Topology imported;
        const PktImport result = importPacketTracerXml(ie9320WithGlcTes(), imported);
        QVERIFY2(result.result.ok, qPrintable(result.result.error));
        QCOMPARE(result.warnings, QStringList());
        QCOMPARE(imported.devices().size(), size_t(1));
        const Device &back = *imported.devices().front();
        QCOMPARE(back.model().id, QString("IE-9320"));
        for (int slot : {4, 6, 7}) {
            QCOMPARE(back.moduleInSlot(slot), QString("GLC-TE"));
            QCOMPARE(back.unsimulatedModule(slot), QString());
        }

        const QStringList ports = portNames(add(t, "2950T-24"));
        QCOMPARE(ports.mid(ports.size() - 2), QStringList({"Gi0/1", "Gi0/2"}));

        // The UI offers only what the template library holds.
        QCOMPARE(offeredNow("1841", 0), QStringList({"HWIC-2T", "WIC-1T", "WIC-2T"}));
        QCOMPARE(offeredNow("2911", 0), QStringList({"HWIC-1GE-SFP", "HWIC-2T"}));
        QCOMPARE(offeredNow("2811", 4), QStringList());
        QCOMPARE(offered("2811", 4), QStringList({"NM-2E2W", "NM-4A/S"}));
        QCOMPARE(offeredNow("ISR4331", 0), QStringList()); // SFP slots are not offered
        QVERIFY(findModel("2911")->inPtLibrary);
        QVERIFY(!findModel("IE-9320-26S2C")->inPtLibrary);
        QVERIFY(findModule("WIC-2T")->inPtLibrary);
        QVERIFY(!findModule("NM-4A/S")->inPtLibrary);
    }
    void accessPointRadioIsInternal()
    {
        Topology t;
        auto *ap = static_cast<AccessPoint *>(add(t, "AccessPoint-PT"));
        QCOMPARE(ap->moduleInSlot(0), QString("PT-REPEATER-NM-1CFE"));
        QCOMPARE(ap->wiredPort().name, QString("FastEthernet0"));
        QVERIFY(!ap->wiredPort().internal);
        int radio = 0;
        for (const auto &iface : ap->interfaces()) {
            if (iface->media == PortMedia::Wireless) {
                QVERIFY(iface->internal);
                QCOMPARE(iface->name, QString("Wireless0/%1").arg(++radio));
            }
        }
        QCOMPARE(radio, 16);
    }
    void models()
    {
        Topology t;
        QCOMPARE(add(t, "Laptop-PT")->name, QString("Laptop1"));
        QCOMPARE(add(t, "Server-PT")->name, QString("Server1"));
        QCOMPARE(add(t, "Hub-PT")->name, QString("Hub1"));
        QCOMPARE(add(t, "3560-24PS")->name, QString("MLSwitch1"));
        Device *r1 = add(t, "2911");
        Device *r2 = add(t, "1941");
        QCOMPARE(r1->name, QString("Router1"));
        QCOMPARE(r2->name, QString("Router2"));
        QCOMPARE(portNames(r1), QStringList({"Gi0/0", "Gi0/1", "Gi0/2"}));
        QCOMPARE(portNames(add(t, "ISR4331")), QStringList({"Gi0/0/0", "Gi0/0/1", "Gi0/0/2"}));
        QCOMPARE(portNames(add(t, "2811")), QStringList({"Fa0/0", "Fa0/1"}));
        QCOMPARE(add(t, "2950-24")->interfaces().size(), size_t(24));
        Device *spt = add(t, "Switch-PT");
        QCOMPARE(named(spt, "FastEthernet3/1").media, PortMedia::Copper);
        QCOMPARE(named(spt, "FastEthernet4/1").media, PortMedia::Fiber);
        QCOMPARE(add(t, "Hub-PT")->interfaces().size(), size_t(6));
        QVERIFY(!findModel("nope"));
        QCOMPARE(findModel("pc-pt")->id, QString("PC-PT"));
        for (const DeviceModel &m : deviceModels()) // every model can be instantiated
            QVERIFY2(t.addDevice(m) != nullptr, qPrintable(m.id));
        // Files without a model get the default model of their kind.
        QCOMPARE(t.addDevice(DeviceKind::Router)->model().id, QString("2911"));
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
        // Packet Tracer 9.0.1's own fitted serial cards clock at 2000000 (STOP 4); Ethernet ports have none.
        QCOMPARE(named(r1, "Serial0/1/0").clockRate, quint32(2000000));
        QCOMPARE(named(r1, "Serial0/1/1").clockRate, quint32(2000000));
        QCOMPARE(named(r1, "GigabitEthernet0/0/0").clockRate, quint32(0));
        QCOMPARE(r1->moduleInSlot(1), QString("HWIC-2T"));

        QCOMPARE(t.setModule(*r1, 4, "HWIC-2T").error, QString("2911 has no slot 4"));
        QCOMPARE(t.setModule(*r2, 2, "HWIC-2T").error, QString("Module HWIC-2T does not fit slot 0/1 of a ISR 4331"));
        QVERIFY(!t.setModule(*r1, 0, "NIM-2T").ok);
        QVERIFY(!t.setModule(*r1, 0, "bogus").ok);
        QVERIFY(!t.setModule(*add(t, "PC-PT"), 0, "HWIC-2T").ok);
        QVERIFY(!t.setModule(*r2, 0, "NIM-2T").ok); // slot index 0 of a 4331 takes an SFP
        QVERIFY(t.setModule(*r2, 2, "NIM-2T").ok);  // slot index 2 is labelled 0/1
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
        QVERIFY(t.setModule(*r1, 1, "HWIC-1GE-SFP").ok);
        QVERIFY(t.links().empty());
        QVERIFY(!sb.link);
        QVERIFY(!r1->interface("Serial0/1/0"));
        QVERIFY(r1->interface("GigabitEthernet0/1/0"));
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
        t.setModule(*hub, 5, ""); // a slot emptied of its default module stays empty

        const QJsonObject saved = toJson(t);
        QCOMPARE(saved["version"].toInt(), 3);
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
        QCOMPARE(loaded.device(laptop->id())->moduleInSlot(0), QString("PT-LAPTOP-NM-1CFE"));
        QCOMPARE(loaded.device(hub->id())->interfaces().size(), size_t(5));
        QVERIFY(!loaded.device(hub->id())->interface("FastEthernet5"));
    }
    void oldFilesStillLoad()
    {
        // Version 1: no models, no cable types.
        const char *v1 = R"({"version":1,"devices":[
            {"id":1,"kind":"pc","hostname":"A","x":0,"y":0,"gateway":"10.0.0.1",
             "interfaces":[{"name":"FastEthernet0","adminUp":true,"address":"10.0.0.5","prefix":24}]},
            {"id":2,"kind":"switch","hostname":"S","x":0,"y":0,"interfaces":[]},
            {"id":3,"kind":"router","hostname":"R","x":0,"y":0,
             "interfaces":[{"name":"GigabitEthernet0/2","adminUp":true,"address":"10.0.0.1","prefix":24}],"routes":[]},
            {"id":4,"kind":"switch","hostname":"S2","x":0,"y":0,"interfaces":[]}],
          "links":[{"a":{"device":1,"interface":"FastEthernet0"},"b":{"device":2,"interface":"FastEthernet0/1"}},
                   {"a":{"device":2,"interface":"GigabitEthernet0/1"},"b":{"device":3,"interface":"GigabitEthernet0/2"}},
                   {"a":{"device":2,"interface":"FastEthernet0/2"},"b":{"device":4,"interface":"FastEthernet0/2"}}]})";
        Topology t;
        const Result r = fromJson(QJsonDocument::fromJson(v1).object(), t);
        QVERIFY2(r.ok, qPrintable(r.error));
        QCOMPARE(t.device(3)->model().id, QString("Router-PT")); // kind-only routers were generic routers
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
