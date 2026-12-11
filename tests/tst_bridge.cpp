#include "app/annotationobject.h"
#include "app/deviceobject.h"
#include "app/simulationcontroller.h"
#include "app/terminalobject.h"
#include "app/topologycontroller.h"

#include "core/pktcheck.h"
#include "core/pktfile.h"
#include "core/placeholder.h"
#include "core/ptxml.h"

#include <QRandomGenerator>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

static DeviceObject *dev(TopologyController &t, int id) { return qobject_cast<DeviceObject *>(t.device(id)); }
static TerminalObject *term(TopologyController &t, int id) { return qobject_cast<TerminalObject *>(dev(t, id)->terminal()); }

class TestBridge : public QObject {
    Q_OBJECT
    struct Lab {
        TopologyController topo;
        SimulationController simulation{&topo};
        int pc1, pc2, sw;
        Lab()
        {
            simulation.pause(); // tests drive the clock explicitly
            pc1 = topo.addDevice("pc", 10, 20);
            pc2 = topo.addDevice("pc", 200, 20);
            sw = topo.addDevice("switch", 100, 100);
            topo.connectDevices(pc1, sw);
            topo.connectDevices(pc2, sw);
            dev(topo, pc1)->setAddress("FastEthernet0", "10.0.0.1", "/24");
            dev(topo, pc2)->setAddress("FastEthernet0", "10.0.0.2", "255.255.255.0");
        }
    };
private slots:
    void structure()
    {
        Lab l;
        QCOMPARE(l.topo.devices().size(), 3);
        QCOMPARE(l.topo.links().size(), 2);
        QCOMPARE(dev(l.topo, l.pc1)->name(), QString("PC1"));
        QCOMPARE(dev(l.topo, l.sw)->kind(), QString("switch"));
        QCOMPARE(dev(l.topo, l.pc1)->x(), 10.0);
        const QVariantMap nic = dev(l.topo, l.pc2)->interfaces()[0].toMap();
        QCOMPARE(nic["ip"].toString(), QString("10.0.0.2"));
        QCOMPARE(nic["prefix"].toInt(), 24);
        QCOMPARE(nic["operUp"].toBool(), true);
        QCOMPARE(nic["peer"].toString(), QString("Switch1 Fa0/2"));
        QCOMPARE(nic["subnetInfo"].toString(), QString("Network 10.0.0.0/24 · Hosts 10.0.0.1 – 10.0.0.254 · Broadcast 10.0.0.255"));
        const QVariantMap link = l.topo.links()[0].toMap();
        QCOMPARE(link["aLabel"].toString(), QString("10.0.0.1/24"));
        QCOMPARE(link["bIf"].toString(), QString("Fa0/1"));
        QVERIFY(l.topo.dirty());
        QCOMPARE(l.topo.addDevice("toaster", 0, 0), -1);
    }
    void categoriesInSidebarOrder()
    {
        TopologyController topo;
        const QVariantList cats = topo.categories();
        QStringList ids;
        for (const QVariant &c : cats)
            ids << c.toMap()["id"].toString();
        QCOMPARE(ids, (QStringList{"end", "routers", "switches", "l3switches", "hubs", "wireless"}));
        QCOMPARE(cats[3].toMap()["label"].toString(), QString("Layer 3 switches"));
        QStringList endModels;
        for (const QVariant &m : cats[0].toMap()["models"].toList())
            endModels << m.toMap()["id"].toString();
        QVERIFY(endModels.contains("PC-PT") && endModels.contains("Laptop-PT") && endModels.contains("Server-PT"));
        for (const QVariant &c : cats)
            for (const QVariant &m : c.toMap()["models"].toList())
                QVERIFY(!sim::findModel(m.toMap()["id"].toString())->id.isEmpty() && sim::findModel(m.toMap()["id"].toString())->kind != sim::DeviceKind::Placeholder);
    }
    void offersOnlyLibraryModels()
    {
        TopologyController topo;
        const auto ids = [](const QVariantList &models) {
            QStringList out;
            for (const QVariant &m : models)
                out << m.toMap()["id"].toString();
            return out;
        };
        QStringList offered;
        for (const QVariant &c : topo.categories())
            offered << ids(c.toMap()["models"].toList());
        QVERIFY(!offered.contains("IE-9320-26S2C"));
        for (const char *id : {"3650-24PS", "IE-9320", "2811"})
            QVERIFY2(offered.contains(id), id);
        for (const QVariant &family : topo.catalog())
            QVERIFY(!ids(family.toMap()["models"].toList()).contains("IE-9320-26S2C"));
        for (const QString &id : offered)
            QVERIFY2(sim::findModel(id)->inPtLibrary, qPrintable(id));
        QCOMPARE(topo.addDevice("IE-9320-26S2C", 0, 0), -1);
        QVERIFY(topo.topology().devices().empty());
        const int pc = topo.addDevice("PC-PT", 0, 0);
        QVERIFY(!ids(topo.quickAddOptions(pc, "auto")["models"].toList()).contains("IE-9320-26S2C"));
        const QVariantMap refused = topo.quickAdd(pc, "IE-9320-26S2C", 100, 100, "auto");
        QCOMPARE(refused["id"].toInt(), -1);
        QVERIFY(!refused["error"].toString().isEmpty());
        QCOMPARE(int(topo.topology().devices().size()), 1);
    }
    void quickAddOptionsGreyOutWhatCannotConnect()
    {
        TopologyController topo;
        const int r = topo.addDevice("2911", 0, 0);
        const auto find = [](const QVariantMap &opts, const QString &id) {
            for (const QVariant &m : opts["models"].toList())
                if (m.toMap()["id"].toString() == id)
                    return m.toMap();
            return QVariantMap{};
        };
        QVariantMap o = topo.quickAddOptions(r, "serial");
        QVERIFY(!find(o, "2911")["ok"].toBool());
        QVERIFY(find(o, "2911")["reason"].toString().contains("serial"));
        QVERIFY(!find(o, "PC-PT")["reason"].toString().contains("module"));
        QVERIFY(!find(o, "Hub-PT")["reason"].toString().contains("module"));
        const int r19 = topo.addDevice("1941", 0, 0);
        QCOMPARE(dev(topo, r)->setModule(0, "HWIC-2T"), QString());
        o = topo.quickAddOptions(r, "serial");
        QVERIFY(find(o, "2911")["reason"].toString().contains("serial module"));
        QVERIFY(find(o, "1941")["reason"].toString().contains("serial module"));
        QVERIFY(topo.connectDevices(r19, r, "serial").contains("module")); // 1941 can be fitted with a serial module
        QVERIFY(!topo.connectDevices(r, topo.addDevice("Hub-PT", 0, 0), "serial").contains("module"));
        const int pc = topo.addDevice("PC-PT", 0, 0);
        o = topo.quickAddOptions(pc, "auto");
        QVERIFY(o["problem"].toString().isEmpty());
        QVERIFY(find(o, "2911")["ok"].toBool());
        QVERIFY(find(o, "2960-24TT")["ok"].toBool());
        QVERIFY(find(o, "Hub-PT")["ok"].toBool());
        const int sw = topo.addDevice("2960-24TT", 0, 0);
        QVERIFY(topo.connectDevices(pc, sw).isEmpty());
        o = topo.quickAddOptions(pc, "auto");
        QVERIFY(!o["problem"].toString().isEmpty());
        QVERIFY(o["problem"].toString().contains(dev(topo, pc)->name()));
        const int ph = topo.topology().addDevice(sim::placeholderModel(), 0, 0)->id();
        QVERIFY(!topo.quickAddOptions(ph, "auto")["problem"].toString().isEmpty());
    }
    void quickAddPlacesAndConnects()
    {
        TopologyController topo;
        const int pc = topo.addDevice("PC-PT", 0, 0);
        const int before = topo.links().size();
        const QVariantMap r = topo.quickAdd(pc, "2960-24TT", 300, 200, "auto");
        const int id = r["id"].toInt();
        QVERIFY2(id >= 0, qPrintable(r["error"].toString()));
        QVERIFY(dev(topo, id) != nullptr);
        const QVariantMap ref = [&] { TopologyController t2; const int d = t2.addDevice("2960-24TT", 300, 200); return QVariantMap{{"x", dev(t2, d)->x()}, {"y", dev(t2, d)->y()}}; }();
        QCOMPARE(dev(topo, id)->x(), ref["x"].toDouble());
        QCOMPARE(dev(topo, id)->y(), ref["y"].toDouble());
        QCOMPARE(topo.links().size(), before + 1);
        QCOMPARE(topo.links().last().toMap()["cable"].toString(), QString("straight"));
        QVERIFY(topo.dirty());
    }
    void quickAddRollsBackOnFailure()
    {
        TopologyController topo;
        const int pc = topo.addDevice("PC-PT", 0, 0);
        const int sw = topo.addDevice("2960-24TT", 0, 0);
        QVERIFY(topo.connectDevices(pc, sw).isEmpty());
        topo.newFile(); // fresh state is clean; rebuild the network, then mark it saved
        const int pc2 = topo.addDevice("PC-PT", 0, 0);
        const int sw2 = topo.addDevice("2960-24TT", 0, 0);
        QVERIFY(topo.connectDevices(pc2, sw2).isEmpty());
        QTemporaryDir dir;
        QCOMPARE(topo.save(QUrl::fromLocalFile(dir.filePath("n.pkt"))), QString());
        QVERIFY(!topo.dirty());
        const int count = topo.devices().size(), links = topo.links().size();
        QSignalSpy spy(&topo, &TopologyController::devicesChanged);
        const QVariantMap r = topo.quickAdd(pc2, "2911", 0, 0, "auto");
        QCOMPARE(r["id"].toInt(), -1);
        QVERIFY(!r["error"].toString().isEmpty());
        QCOMPARE(topo.devices().size(), count);
        QCOMPARE(topo.links().size(), links);
        QVERIFY(!topo.dirty());
        QCOMPARE(spy.count(), 0);
        (void)pc; (void)sw;
    }
    void validation()
    {
        Lab l;
        DeviceObject *pc = dev(l.topo, l.pc1);
        QVERIFY(!pc->setAddress("FastEthernet0", "10.0.0", "/24").isEmpty());
        QVERIFY(!pc->setAddress("FastEthernet0", "10.0.0.5", "255.0.255.0").isEmpty());
        QVERIFY(!pc->setAddress("FastEthernet0", "10.0.0.255", "/24").isEmpty());
        QVERIFY(!pc->setAddress("FastEthernet0", "10.0.0.5", "/33").isEmpty());
        QCOMPARE(pc->interfaces()[0].toMap()["ip"].toString(), QString("10.0.0.1"));
        QCOMPARE(pc->setAddress("FastEthernet0", " 10.0.0.9 ", "24"), QString());
        QCOMPARE(pc->interfaces()[0].toMap()["ip"].toString(), QString("10.0.0.9"));
        QCOMPARE(pc->setAddress("FastEthernet0", "", ""), QString());
        QCOMPARE(pc->interfaces()[0].toMap()["ip"].toString(), QString());
        QVERIFY(!pc->setGateway("nope").isEmpty());
        QCOMPARE(pc->setGateway("10.0.0.254"), QString());
        QCOMPARE(pc->gateway(), QString("10.0.0.254"));
        QCOMPARE(pc->setGateway(""), QString());
        QCOMPARE(pc->gateway(), QString());
        QVERIFY(!pc->setName("  ").isEmpty());
        QVERIFY(!pc->setName(QString(65, 'x')).isEmpty());
        QCOMPARE(pc->setName("ISP ROUTER"), QString());
        QCOMPARE(pc->name(), QString("ISP ROUTER"));
        QCOMPARE(pc->setName("Alice"), QString());
        QCOMPARE(pc->name(), QString("Alice"));
        QVERIFY(!dev(l.topo, l.sw)->setAddress("FastEthernet0/1", "10.0.0.3", "/24").isEmpty());

        const int r = l.topo.addDevice("router", 0, 0);
        DeviceObject *router = dev(l.topo, r);
        QCOMPARE(router->setAddress("GigabitEthernet0/0", "10.0.0.254", "/24"), QString());
        QCOMPARE(router->setAddress("GigabitEthernet0/1", "10.0.0.130", "/25"),
                 QString("10.0.0.128/25 overlaps with GigabitEthernet0/0"));
        router->setAdminUp("GigabitEthernet0/0", true);
        QVERIFY(router->interfaces()[0].toMap()["adminUp"].toBool());
        QCOMPARE(router->addRoute("10.9.0.5", "/16", "10.0.0.1"),
                 QString("10.9.0.5 is not a network address for /16 — did you mean 10.9.0.0?"));
        QVERIFY(!router->addRoute("10.9.0.0", "/16", "10.0.0.254").isEmpty()); // itself
        QCOMPARE(router->addRoute("10.9.0.0", "/16", "10.0.0.1"), QString());
        QCOMPARE(router->routes().size(), 1);
        QCOMPARE(router->routes()[0].toMap()["active"].toBool(), false); // Gi0/0 not cabled
        router->removeRoute(5);
        router->removeRoute(0);
        QCOMPARE(router->routes().size(), 0);
    }
    void cabling()
    {
        Lab l;
        QCOMPARE(l.topo.connectDevices(l.pc1, l.sw), QString("PC1 has no free port"));
        QCOMPARE(l.topo.connectDevices(l.pc1, l.pc1), QString("Cannot connect a device to itself"));
        const int linkId = l.topo.links()[0].toMap()["linkId"].toInt();
        QVERIFY(!l.topo.freePorts(l.sw).contains("FastEthernet0/1"));
        QVERIFY(!l.topo.setLinkPort(linkId, l.sw, "FastEthernet0/2").isEmpty()); // occupied
        QCOMPARE(l.topo.links().size(), 2);
        QCOMPARE(l.topo.setLinkPort(linkId, l.sw, "GigabitEthernet0/1"), QString());
        QCOMPARE(l.topo.links().size(), 2);
        QVERIFY(l.topo.freePorts(l.sw).contains("FastEthernet0/1"));
        l.topo.removeLink(l.topo.links()[0].toMap()["linkId"].toInt());
        QCOMPARE(l.topo.links().size(), 1);
    }
    void catalogAndCables()
    {
        TopologyController topo;
        QCOMPARE(topo.catalog().size(), 6);
        QCOMPARE(topo.catalog()[5].toMap()["family"].toString(), QString("Routers"));
        QCOMPARE(topo.catalog()[5].toMap()["models"].toList()[0].toMap()["id"].toString(), QString("2911"));
        QCOMPARE(topo.cableTypes().size(), 5);
        QCOMPARE(topo.cableTypes()[0].toMap()["id"].toString(), QString("auto"));

        const int laptop = topo.addDevice("Laptop-PT", 0, 0);
        const int hub = topo.addDevice("Hub-PT", 0, 0);
        const int r1 = topo.addDevice("2911", 0, 0);
        const int r2 = topo.addDevice("1941", 0, 0);
        const int mls = topo.addDevice("3560-24PS", 0, 0);
        QCOMPARE(dev(topo, laptop)->kind(), QString("pc"));
        QCOMPARE(dev(topo, laptop)->icon(), QString("laptop"));
        QCOMPARE(dev(topo, laptop)->model(), QString("Laptop"));
        QVERIFY(!dev(topo, hub)->hasTerminal());
        QVERIFY(dev(topo, hub)->terminal() == nullptr);
        QVERIFY(dev(topo, mls)->canRoute() && dev(topo, mls)->hasMacTable());
        QVERIFY(dev(topo, r1)->canRoute() && !dev(topo, r1)->hasMacTable());

        // Automatic cable, then a deliberately wrong one.
        QCOMPARE(topo.connectDevices(laptop, hub), QString());
        QVariantMap link = topo.links()[0].toMap();
        QCOMPARE(link["cable"].toString(), QString("straight"));
        QVERIFY(link["cableOk"].toBool());
        QCOMPARE(topo.setLinkCable(link["linkId"].toInt(), "cross"), QString());
        link = topo.links()[0].toMap();
        QVERIFY(!link["cableOk"].toBool());
        QCOMPARE(link["cableNeeded"].toString(), QString("straight-through"));
        QVERIFY(!link["aUp"].toBool());
        QCOMPARE(topo.diagnostics().size(), 1);
        QVERIFY(!topo.setLinkCable(link["linkId"].toInt(), "fiber").isEmpty());
        QCOMPARE(topo.setLinkCable(link["linkId"].toInt(), "auto"), QString());
        QVERIFY(topo.links()[0].toMap()["aUp"].toBool());
        QCOMPARE(topo.setLinkCable(link["linkId"].toInt(), "rope"), QString("Unknown cable type"));

        // Serial needs a module; the error says so.
        QCOMPARE(topo.connectDevices(r1, r2, "serial"),
                 QString("Router1 has no free serial port — add a module in its Config tab"));
        QCOMPARE(dev(topo, r1)->moduleSlots().size(), 4);
        QCOMPARE(dev(topo, r1)->moduleSlots()[0].toMap()["options"].toList().size(), 2);
        QCOMPARE(dev(topo, r1)->moduleSlots()[1].toMap()["label"].toString(), QString("0/1"));
        QCOMPARE(dev(topo, r1)->setModule(0, "HWIC-2T"), QString());
        QCOMPARE(dev(topo, r2)->setModule(1, "HWIC-2T"), QString());
        QVERIFY(!dev(topo, r2)->setModule(1, "NIM-2T").isEmpty());
        QCOMPARE(topo.connectDevices(r1, r2, "serial"), QString());
        QVariantMap serial = topo.links()[1].toMap();
        QCOMPARE(serial["aIf"].toString(), QString("Se0/0/0"));
        QCOMPARE(serial["bIf"].toString(), QString("Se0/1/0"));
        QCOMPARE(dev(topo, r1)->interfaces()[3].toMap()["media"].toString(), QString("serial"));
        // Moving an end to a port of another medium is refused; same medium keeps the cable.
        QCOMPARE(topo.setLinkPort(serial["linkId"].toInt(), r1, "GigabitEthernet0/0"),
                 QString("GigabitEthernet0/0 is a copper port; the other end is serial"));
        QCOMPARE(topo.setLinkPort(serial["linkId"].toInt(), r1, "Serial0/0/1"), QString());
        QCOMPARE(topo.links()[1].toMap()["cable"].toString(), QString("serial"));
        // Removing the module unplugs the cable.
        QCOMPARE(dev(topo, r1)->setModule(0, ""), QString());
        QCOMPARE(topo.links().size(), 1);

        // Layer 3 switch controls.
        DeviceObject *l3 = dev(topo, mls);
        QVERIFY(!l3->ipRouting());
        QVERIFY(!l3->setAddress("FastEthernet0/1", "10.0.0.1", "/24").isEmpty());
        QVERIFY(!l3->interfaces()[0].toMap()["routable"].toBool());
        l3->setSwitchport("FastEthernet0/1", false);
        QVERIFY(l3->interfaces()[0].toMap()["routable"].toBool());
        QCOMPARE(l3->setAddress("FastEthernet0/1", "10.0.0.1", "/24"), QString());
        l3->setIpRouting(true);
        QVERIFY(l3->ipRouting());
        QCOMPARE(l3->addRoute("0.0.0.0", "/0", "10.0.0.254"), QString());
        QCOMPARE(l3->routes().size(), 1);
        QCOMPARE(qobject_cast<TerminalObject *>(l3->terminal())->prompt(), QString("MLSwitch1>"));
    }
    void annotations()
    {
        QTemporaryDir dir;
        const QUrl url = QUrl::fromLocalFile(dir.filePath("notes.pkt"));
        Lab l;
        QCOMPARE(l.topo.save(url), QString());
        QVERIFY(!l.topo.dirty());
        QSignalSpy listSpy(&l.topo, &TopologyController::annotationsChanged);

        const int box = l.topo.addAnnotation("box", 10, 20, 300, 200, "#22c55e");
        const int text = l.topo.addAnnotation("text", 50, 60, 0, 0, "#ef4444");
        QCOMPARE(l.topo.addAnnotation("circle", 0, 0, 1, 1, "#000000"), -1);
        QCOMPARE(l.topo.annotations().size(), 2);
        QCOMPARE(listSpy.count(), 2);
        QVERIFY(l.topo.dirty());
        auto *b = qobject_cast<AnnotationObject *>(l.topo.annotation(box));
        auto *t = qobject_cast<AnnotationObject *>(l.topo.annotation(text));
        QVERIFY(b && t);
        QCOMPARE(b->kind(), QString("box"));
        t->setText("Sales LAN");
        t->setFontSize(500);
        QCOMPARE(t->fontSize(), 72);
        b->setColor("not a colour");
        QCOMPARE(b->color(), QString("#22c55e"));
        b->setGeometry(0, 0, 1, 1); // boxes keep a usable size
        QCOMPARE(b->width(), AnnotationObject::kMinBoxSize);
        b->setGeometry(10, 20, 300, 200);
        b->moveBy(5, -5);
        QCOMPARE(b->x(), 15.0);
        QCOMPARE(b->y(), 15.0);

        // Editing an annotation marks the document dirty again after a save.
        QCOMPARE(l.topo.save(url), QString());
        QVERIFY(!l.topo.dirty());
        t->setText("Sales");
        QVERIFY(l.topo.dirty());
        QCOMPARE(l.topo.save(url), QString());

        l.topo.removeAnnotation(b->annotationId());
        l.topo.removeAnnotation(12345);
        QCOMPARE(l.topo.annotations().size(), 1);
        QVERIFY(l.topo.dirty());
        l.topo.newFile();
        QCOMPARE(l.topo.annotations().size(), 0);
    }
    // Packet Tracer files do not get NetSim's boxes and text notes (design §9.4): every save warns,
    // and they stay on the canvas for the session.
    void annotationsWarnAndStay()
    {
        QTemporaryDir dir;
        const QUrl url = QUrl::fromLocalFile(dir.filePath("notes.pkt"));
        Lab l;
        l.topo.addAnnotation("box", 10, 20, 300, 200, "#22c55e");
        l.topo.addAnnotation("text", 50, 60, 0, 0, "#ef4444");
        const QString warning = "2 boxes and text notes are not saved in Packet Tracer files yet; "
                                "they will be missing when the file is opened again.";
        QCOMPARE(l.topo.save(url), QString());
        QVERIFY2(l.topo.saveWarnings().contains(warning), qPrintable(l.topo.saveWarnings().join('\n')));
        QCOMPARE(l.topo.annotations().size(), 2);
        QCOMPARE(l.topo.save(url), QString()); // and again on every later save
        QVERIFY(l.topo.saveWarnings().contains(warning));
        QCOMPARE(l.topo.annotations().size(), 2);
        QCOMPARE(qobject_cast<AnnotationObject *>(l.topo.annotations()[0])->width(), 300.0);

        Lab m;
        QCOMPARE(m.topo.load(url), QString());
        QCOMPARE(m.topo.annotations().size(), 0);
        QCOMPARE(m.topo.devices().size(), 3);
    }
    void wireless()
    {
        TopologyController topo;
        const int ap = topo.addDevice("AccessPoint-PT", 0, 0);
        const int laptop = topo.addDevice("Laptop-PT", 100, 0);
        DeviceObject *a = dev(topo, ap), *l = dev(topo, laptop);
        QCOMPARE(a->kind(), QString("accesspoint"));
        QVERIFY(!a->hasTerminal());
        QVERIFY(a->wireless());
        QCOMPARE(a->ssid(), QString("Default"));
        QCOMPARE(a->range(), 250.0);
        QVERIFY(!l->wireless()); // wired card by default
        QVERIFY(l->moduleSlots()[0].toMap()["required"].toBool());
        QVERIFY(!l->setModule(0, "").isEmpty());
        QCOMPARE(l->setModule(0, "PT-LAPTOP-NM-1W"), QString());
        QVERIFY(l->wireless());
        QCOMPARE(l->wirelessClients(), 1); // a fresh card joins "Default", as in Packet Tracer
        QCOMPARE(l->setWireless("Other", ""), QString());
        QCOMPARE(l->wirelessClients(), 0);

        QVERIFY(!l->setWireless("Default", "short").isEmpty());
        QVERIFY(!a->setWireless("", "").isEmpty());
        QVERIFY(!l->setWireless(QString(40, 'x'), "").isEmpty());
        QCOMPARE(l->setWireless("Default", ""), QString());
        QCOMPARE(l->wirelessClients(), 1);
        QCOMPARE(a->wirelessClients(), 1);
        QCOMPARE(topo.links().size(), 1);
        QVERIFY(topo.links()[0].toMap()["wireless"].toBool());
        QVERIFY(topo.setLinkCable(topo.links()[0].toMap()["linkId"].toInt(), "cross") != QString());

        // Dragging out of range drops the association and tells the view.
        QSignalSpy changed(&topo, &TopologyController::changed);
        l->setPosition(120, 0);
        QCOMPARE(changed.count(), 0); // still in range: no rebuild while dragging
        l->setPosition(900, 0);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(topo.links().size(), 0);
        QCOMPARE(topo.diagnostics().size(), 1);
        a->setRange(1000);
        QCOMPARE(topo.links().size(), 1);
        a->setRadioEnabled(false);
        QCOMPARE(topo.links().size(), 0);
        // A cable cannot be drawn to a wireless card.
        QVERIFY(!topo.connectDevices(ap, laptop).isEmpty());
        topo.removeDevice(ap);
        QCOMPARE(topo.devices().size(), 1);
    }
    void dhcp()
    {
        TopologyController topo;
        SimulationController simulation(&topo);
        simulation.pause();
        const int sw = topo.addDevice("2960-24TT", 0, 0);
        const int pcA = topo.addDevice("PC-PT", 0, 0), srv = topo.addDevice("Server-PT", 0, 0);
        const int r = topo.addDevice("2911", 0, 0);
        topo.connectDevices(pcA, sw);
        topo.connectDevices(r, sw);
        DeviceObject *router = dev(topo, r), *pc = dev(topo, pcA);
        QVERIFY(router->hasDhcpServer() && dev(topo, srv)->hasDhcpServer() && dev(topo, sw)->hasDhcpServer());
        QVERIFY(!pc->hasDhcpServer());
        router->setAdminUp("GigabitEthernet0/0", true);
        QCOMPARE(router->setAddress("GigabitEthernet0/0", "10.0.0.1", "/24"), QString());

        // The pool form validates before it creates anything.
        QVERIFY(!router->setDhcpPool("two words", "10.0.0.0", "/24", "", "").isEmpty());
        QVERIFY(!router->setDhcpPool("LAN", "10.0.0", "/24", "", "").isEmpty());
        QVERIFY(!router->setDhcpPool("LAN", "10.0.0.0", "/24", "10.0.1.1", "").isEmpty()); // gateway outside
        QVERIFY(!router->setDhcpPool("LAN", "10.0.0.0", "/31", "", "").isEmpty());
        QCOMPARE(router->dhcpPools().size(), 0);
        QCOMPARE(router->setDhcpPool("LAN", "10.0.0.0", "255.255.255.0", "10.0.0.1", "10.0.0.53"), QString());
        QVERIFY(!router->setDhcpPool("OTHER", "10.0.0.128", "/25", "", "").isEmpty()); // overlaps
        QCOMPARE(router->dhcpPools().size(), 1);
        const QVariantMap pool = router->dhcpPools()[0].toMap();
        QCOMPARE(pool["network"].toString(), QString("10.0.0.0/24"));
        QCOMPARE(pool["summary"].toString(), QString("10.0.0.1 – 10.0.0.254 · gateway 10.0.0.1 · DNS 10.0.0.53"));
        QVERIFY(!router->addDhcpExcluded("10.0.0.x", "").isEmpty());
        QVERIFY(!router->addDhcpExcluded("10.0.0.9", "10.0.0.2").isEmpty());
        QCOMPARE(router->addDhcpExcluded("10.0.0.2", "10.0.0.9"), QString());
        QCOMPARE(router->addDhcpExcluded("10.0.0.11", ""), QString());
        QCOMPARE(router->dhcpExcluded()[0].toMap()["text"].toString(), QString("10.0.0.2 – 10.0.0.9"));
        router->removeDhcpExcluded(1);
        QCOMPARE(router->dhcpExcluded().size(), 1);

        // The computer asks for its address; a lease arriving does not count as an edit.
        QCOMPARE(pc->setAddress("FastEthernet0", "10.0.0.77", "/24"), QString());
        pc->setDhcpClient(true);
        QVERIFY(pc->dhcpClient());
        QCOMPARE(pc->dhcpState(), QString("asking"));
        QVERIFY(!pc->setAddress("FastEthernet0", "10.0.0.77", "/24").isEmpty());
        QTemporaryDir dir;
        QCOMPARE(topo.save(QUrl::fromLocalFile(dir.filePath("dhcp.pkt"))), QString());
        QVERIFY(!topo.dirty());
        QSignalSpy changed(pc, &DeviceObject::changed);
        for (int i = 0; i < 20; ++i)
            simulation.tick(16); // through the controller, so the event list is filled
        topo.topology().sim().runUntilIdle();
        QVERIFY(changed.count() > 0);
        QVERIFY(!topo.dirty());
        QCOMPARE(pc->dhcpState(), QString("bound"));
        QCOMPARE(pc->dhcpStatus(), QString("Address from DHCP server 10.0.0.1 · DNS 10.0.0.53"));
        QCOMPARE(pc->interfaces()[0].toMap()["ip"].toString(), QString("10.0.0.10"));
        QCOMPARE(pc->gateway(), QString("10.0.0.1"));
        QCOMPARE(router->dhcpLeases().size(), 1);
        QCOMPARE(router->dhcpLeases()[0].toMap()["ip"].toString(), QString("10.0.0.10"));
        QCOMPARE(router->dhcpLeases()[0].toMap()["pool"].toString(), QString("LAN"));
        // The exchange is shown as DHCP packets with their fields.
        bool sawOffer = false;
        for (int row = 0; row < simulation.events()->rowCount(); ++row) {
            const QModelIndex index = simulation.events()->index(row, 0);
            if (simulation.events()->data(index, EventListModel::KindRole).toString() == "dhcp"
                && simulation.events()->data(index, EventListModel::SummaryRole).toString().startsWith("DHCP Offer"))
                sawOffer = true;
        }
        QVERIFY(sawOffer);

        // Updating a pool keeps its name; removing it leaves the client without a server.
        QCOMPARE(router->setDhcpPool("lan", "10.0.0.0", "/24", "", ""), QString());
        QCOMPARE(router->dhcpPools().size(), 1);
        QCOMPARE(router->dhcpPools()[0].toMap()["router"].toString(), QString());
        router->removeDhcpPool("LAN");
        pc->renewDhcp();
        topo.topology().sim().runUntilIdle();
        QCOMPARE(pc->dhcpState(), QString("failed"));
        QVERIFY(pc->interfaces()[0].toMap()["ip"].toString().startsWith("169.254."));
        QStringList hints;
        for (const QVariant &d : topo.diagnostics())
            hints << d.toMap()["message"].toString();
        QVERIFY2(hints.join('\n').contains("got no answer from a DHCP server"), qPrintable(hints.join('\n')));
        pc->setDhcpClient(false);
        QCOMPARE(pc->interfaces()[0].toMap()["ip"].toString(), QString());

        // Relay
        QVERIFY(!router->setHelperAddress("GigabitEthernet0/0", "nonsense").isEmpty());
        QVERIFY(!router->setHelperAddress("GigabitEthernet0/0", "10.0.0.1").isEmpty()); // itself
        QCOMPARE(router->setHelperAddress("GigabitEthernet0/0", "10.9.9.9"), QString());
        QCOMPARE(router->interfaces()[0].toMap()["helper"].toString(), QString("10.9.9.9"));
        QCOMPARE(router->setHelperAddress("GigabitEthernet0/0", ""), QString());
        QCOMPARE(router->interfaces()[0].toMap()["helper"].toString(), QString());
    }
    void vlans()
    {
        TopologyController topo;
        SimulationController simulation(&topo);
        simulation.pause();
        const int sw = topo.addDevice("2960-24TT", 0, 0);
        const int pcA = topo.addDevice("PC-PT", 0, 0), pcB = topo.addDevice("PC-PT", 0, 0);
        const int r = topo.addDevice("2911", 0, 0);
        topo.connectDevices(pcA, sw);
        topo.connectDevices(pcB, sw);
        topo.connectDevices(r, sw);
        DeviceObject *s = dev(topo, sw), *router = dev(topo, r);
        QVERIFY(s->hasVlans() && !router->hasVlans());
        QCOMPARE(s->vlans().size(), 1);

        QVERIFY(!s->createVlan("0", "x").isEmpty());
        QVERIFY(!s->createVlan("10", "two words").isEmpty());
        QCOMPARE(s->createVlan("10", "Sales"), QString());
        QCOMPARE(s->setAccessVlan("FastEthernet0/1", "10"), QString());
        QCOMPARE(s->setAccessVlan("FastEthernet0/2", "20"), QString()); // created on demand
        QVERIFY(!s->setAccessVlan("FastEthernet0/2", "abc").isEmpty());
        QCOMPARE(s->vlans().size(), 3);
        QCOMPARE(s->vlans()[1].toMap()["name"].toString(), QString("Sales"));
        QCOMPARE(s->vlans()[1].toMap()["ports"].toString(), QString("Fa0/1"));
        s->setPortMode("FastEthernet0/3", "trunk");
        QCOMPARE(s->setNativeVlan("FastEthernet0/3", "99"), QString());
        QCOMPARE(s->setAllowedVlans("FastEthernet0/3", "10, 20,30-31"), QString());
        QVERIFY(!s->setAllowedVlans("FastEthernet0/3", "9-3").isEmpty());
        const QVariantMap trunk = s->interfaces()[2].toMap();
        QVERIFY(trunk["trunk"].toBool());
        QCOMPARE(trunk["nativeVlan"].toInt(), 99);
        QCOMPARE(trunk["allowedVlans"].toString(), QString("10,20,30,31"));
        QCOMPARE(s->setAllowedVlans("FastEthernet0/3", "all"), QString());
        QCOMPARE(s->setNativeVlan("FastEthernet0/3", "1"), QString());
        QCOMPARE(topo.links()[2].toMap()["bVlan"].toString(), QString("trunk"));
        QCOMPARE(topo.links()[0].toMap()["bVlan"].toString(), QString("VLAN 10"));

        // Router on a stick through the form.
        router->setAdminUp("GigabitEthernet0/0", true);
        QCOMPARE(router->addSubinterface("GigabitEthernet0/0", "10"), QString());
        QCOMPARE(router->addSubinterface("GigabitEthernet0/0", "20"), QString());
        QCOMPARE(router->addSubinterface("GigabitEthernet0/0", "10"), QString("Gi0/0.10 already exists"));
        QVERIFY(!router->addSubinterface("GigabitEthernet0/0", "nope").isEmpty());
        const QVariantMap sub = router->interfaces()[1].toMap();
        QCOMPARE(sub["name"].toString(), QString("GigabitEthernet0/0.10"));
        QVERIFY(sub["subinterface"].toBool() && sub["virtual"].toBool() && sub["routable"].toBool());
        QCOMPARE(sub["vlan"].toInt(), 10);
        QCOMPARE(router->setAddress("GigabitEthernet0/0.10", "10.0.10.254", "/24"), QString());
        QCOMPARE(router->setAddress("GigabitEthernet0/0.20", "10.0.20.254", "/24"), QString());
        dev(topo, pcA)->setAddress("FastEthernet0", "10.0.10.1", "/24");
        dev(topo, pcA)->setGateway("10.0.10.254");
        dev(topo, pcB)->setAddress("FastEthernet0", "10.0.20.1", "/24");
        dev(topo, pcB)->setGateway("10.0.20.254");
        QCOMPARE(topo.diagnostics().size(), 0);
        QVERIFY(!topo.freePorts(r).contains("GigabitEthernet0/0.10")); // not something to cable
        TerminalObject *t = term(topo, pcA);
        t->submit("ping 10.0.20.1");
        for (int i = 0; i < 400 && t->busy(); ++i)
            simulation.tick(16);
        QVERIFY2(t->text().contains("Received = 4"), qPrintable(t->text()));
        // The tag is visible in the event list and the header inspector.
        const QAbstractItemModel *events = simulation.events();
        int tagged = -1;
        for (int row = 0; row < events->rowCount() && tagged < 0; ++row) {
            if (events->data(events->index(row, 0), EventListModel::SummaryRole).toString().contains("[VLAN 10]"))
                tagged = events->data(events->index(row, 0), EventListModel::TraceIdRole).toInt();
        }
        QVERIFY(tagged > 0);
        simulation.select(tagged);
        QCOMPARE(simulation.selectedEvent()["layers"].toList()[1].toMap()["title"].toString(), QString("802.1Q VLAN tag"));

        // Management address and gateway of the layer 2 switch.
        QCOMPARE(s->addVlanInterface("10"), QString());
        QCOMPARE(s->addVlanInterface("10"), QString("Vlan10 already exists"));
        QCOMPARE(s->setAddress("Vlan10", "10.0.10.2", "/24"), QString());
        QVERIFY(!s->setGateway("x").isEmpty());
        QCOMPARE(s->setGateway("10.0.10.254"), QString());
        QCOMPARE(s->gateway(), QString("10.0.10.254"));
        t->submit("ping 10.0.10.2");
        for (int i = 0; i < 400 && t->busy(); ++i)
            simulation.tick(16);
        QVERIFY(t->text().endsWith("Average = 2ms\n\n") || t->text().contains("Lost = 0"));
        QCOMPARE(s->setGateway(""), QString());
        QCOMPARE(s->gateway(), QString());
        s->removeVirtualInterface("Vlan10");
        router->removeVirtualInterface("GigabitEthernet0/0.20");
        QVERIFY(!router->interfaces()[2].toMap()["subinterface"].toBool());
        QCOMPARE(s->removeVlan(1), QString("The default VLAN 1 cannot be removed"));
        QCOMPARE(s->removeVlan(20), QString());
    }
    void eventsAndHintsUseTheDisplayName()
    {
        Lab l;
        QCOMPARE(dev(l.topo, l.pc1)->setName("ISP ROUTER"), QString());
        l.simulation.setMode("simulation");
        term(l.topo, l.pc1)->submit("ping 10.0.0.2");
        l.simulation.step();
        const QAbstractItemModel *events = l.simulation.events();
        QCOMPARE(events->data(events->index(0, 0), EventListModel::DeviceRole).toString(), QString("ISP ROUTER"));
        // A cable between two computers that share a subnet is fine; give one a clashing address.
        dev(l.topo, l.pc2)->setAddress("FastEthernet0", "10.0.0.1", "/24");
        QStringList hints;
        for (const QVariant &d : l.topo.diagnostics())
            hints << d.toMap()["message"].toString();
        QVERIFY2(hints.join('\n').contains("ISP ROUTER"), qPrintable(hints.join('\n')));
    }
    void simulationModeSteps()
    {
        Lab l;
        l.simulation.setMode("simulation");
        QVERIFY(!l.simulation.playing());
        QSignalSpy moved(&l.simulation, &SimulationController::packetMoved);
        TerminalObject *t = term(l.topo, l.pc1);
        t->submit("ping 10.0.0.2");
        QVERIFY(t->busy());
        QVERIFY(t->text().startsWith("C:\\>ping 10.0.0.2\n"));
        QCOMPARE(l.simulation.eventCount(), 0);

        l.simulation.step();
        QCOMPARE(l.simulation.eventCount(), 1); // PC1 sends the ARP request
        QCOMPARE(moved.count(), 1);
        QCOMPARE(moved[0][1].toInt(), l.pc1);
        QCOMPARE(moved[0][2].toString(), QString("arp"));
        const QAbstractItemModel *events = l.simulation.events();
        QCOMPARE(events->data(events->index(0, 0), EventListModel::DeviceRole).toString(), QString("PC1"));
        QCOMPARE(events->data(events->index(0, 0), EventListModel::ActionRole).toString(), QString("Sent"));

        int before = l.simulation.eventCount();
        l.simulation.step();
        QVERIFY(l.simulation.eventCount() > before);

        l.simulation.select(1);
        const QVariantMap selected = l.simulation.selectedEvent();
        QCOMPARE(selected["device"].toString(), QString("PC1"));
        const QVariantList layers = selected["layers"].toList();
        QCOMPARE(layers.size(), 2);
        QCOMPARE(layers[1].toMap()["title"].toString(), QString("ARP"));
        l.simulation.select(99999);
        QVERIFY(l.simulation.selectedEvent().isEmpty());

        for (int i = 0; i < 200 && t->busy(); ++i)
            l.simulation.step();
        QVERIFY(!t->busy());
        QVERIFY(t->text().contains("Received = 4"));

        l.simulation.reset();
        QCOMPARE(l.simulation.eventCount(), 0);
    }
    void realtimeTick()
    {
        Lab l;
        TerminalObject *t = term(l.topo, l.pc1);
        t->submit("ping 10.0.0.2");
        for (int i = 0; i < 400 && t->busy(); ++i)
            l.simulation.tick(16);
        QVERIFY(!t->busy());
        QVERIFY(t->text().contains("Lost = 0 (0% loss)"));
        QVERIFY(l.simulation.eventCount() > 0);
        l.simulation.setSpeed(100);
        QCOMPARE(l.simulation.speed(), 4.0);
    }
    void stormStaysResponsive()
    {
        Lab l;
        const int sw2 = l.topo.addDevice("switch", 0, 0);
        const int sw3 = l.topo.addDevice("switch", 0, 0);
        for (int n = 0; n < 2; ++n) {
            l.topo.connectDevices(l.sw, sw2);
            l.topo.connectDevices(sw2, sw3);
            l.topo.connectDevices(sw3, l.sw);
        }
        QVERIFY(!l.topo.diagnostics().isEmpty());
        term(l.topo, l.pc1)->submit("ping 10.0.0.77");
        QElapsedTimer timer;
        timer.start();
        for (int i = 0; i < 100; ++i)
            l.simulation.tick(16);
        QVERIFY(timer.elapsed() < 5000);
        QVERIFY(l.simulation.eventCount() <= EventListModel::kMaxRows);
        // Breaking the ring lets the network settle again.
        l.topo.removeDevice(sw2);
        l.topo.removeDevice(sw3);
        for (int i = 0; i < 1000; ++i)
            l.simulation.tick(16);
        QVERIFY(!term(l.topo, l.pc1)->busy());
    }
    void removeDeviceWhilePinging()
    {
        Lab l;
        term(l.topo, l.pc1)->submit("ping 10.0.0.2");
        l.simulation.tick(100);
        l.topo.removeDevice(l.pc1);
        QCOMPARE(l.topo.devices().size(), 2);
        for (int i = 0; i < 100; ++i)
            l.simulation.tick(16);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!l.topo.device(l.pc1));
    }
    void saveLoad()
    {
        QTemporaryDir dir;
        const QUrl url = QUrl::fromLocalFile(dir.filePath("lab.pkt"));
        Lab l;
        QCOMPARE(l.topo.save(url), QString());
        QVERIFY(!l.topo.dirty());
        QCOMPARE(l.topo.fileName(), QString("lab.pkt"));
        term(l.topo, l.pc1)->submit("ping 10.0.0.2");
        l.simulation.tick(50);

        l.topo.newFile();
        QCOMPARE(l.topo.devices().size(), 0);
        QCOMPARE(l.simulation.eventCount(), 0);
        QCOMPARE(l.topo.fileName(), QString());
        const int fresh = l.topo.addDevice("router", 0, 0);
        QCOMPARE(dev(l.topo, fresh)->kind(), QString("router")); // id 1 reused, wrapper is not stale

        QCOMPARE(l.topo.load(url), QString());
        QCOMPARE(l.topo.devices().size(), 3);
        QCOMPARE(l.topo.links().size(), 2);
        QVERIFY(!l.topo.dirty());
        QCOMPARE(dev(l.topo, l.pc1)->kind(), QString("pc"));
        TerminalObject *t = term(l.topo, l.pc1);
        t->submit("ping 10.0.0.2");
        for (int i = 0; i < 400 && t->busy(); ++i)
            l.simulation.tick(16);
        QVERIFY(t->text().contains("Received = 4"));

        // Failed loads leave everything in place.
        QVERIFY(!l.topo.load(QUrl::fromLocalFile(dir.filePath("missing.pkt"))).isEmpty());
        QCOMPARE(l.topo.devices().size(), 3);
        QCOMPARE(l.topo.fileName(), QString("lab.pkt"));
        QVERIFY(!l.topo.save(QUrl::fromLocalFile("/nonexistent-dir/x.pkt")).isEmpty());
    }
    void opensPacketTracerFiles()
    {
        QTemporaryDir dir;
        const QByteArray xml =
            "<PACKETTRACER5><VERSION>9.0.1</VERSION><NETWORK><DEVICES>"
            "<DEVICE><ENGINE><TYPE model=\"PC-PT\">Pc</TYPE><NAME>Alice</NAME><SAVE_REF_ID>a</SAVE_REF_ID>"
            "<MODULE><PORT><IP>10.0.0.1</IP><SUBNET>255.255.255.0</SUBNET><PORT_DHCP_ENABLE>false</PORT_DHCP_ENABLE></PORT></MODULE>"
            "</ENGINE><WORKSPACE><LOGICAL><X>100</X><Y>120</Y></LOGICAL></WORKSPACE></DEVICE>"
            "<DEVICE><ENGINE><TYPE model=\"PC-PT\">Pc</TYPE><NAME>Bob</NAME><SAVE_REF_ID>b</SAVE_REF_ID>"
            "<MODULE><PORT><IP>10.0.0.2</IP><SUBNET>255.255.255.0</SUBNET><PORT_DHCP_ENABLE>false</PORT_DHCP_ENABLE></PORT></MODULE>"
            "</ENGINE><WORKSPACE><LOGICAL><X>300</X><Y>120</Y></LOGICAL></WORKSPACE></DEVICE>"
            "<DEVICE><ENGINE><TYPE model=\"Cloud-PT\">Cloud</TYPE><NAME>Net</NAME><SAVE_REF_ID>c</SAVE_REF_ID></ENGINE></DEVICE>"
            "</DEVICES><LINKS><LINK><TYPE>eCopper</TYPE><CABLE><FROM>a</FROM><PORT>FastEthernet0</PORT><TO>b</TO>"
            "<PORT>FastEthernet0</PORT><TYPE>eCrossOver</TYPE></CABLE></LINK></LINKS></NETWORK></PACKETTRACER5>";
        QFile pkt(dir.filePath("lab.pkt"));
        QVERIFY(pkt.open(QIODevice::WriteOnly));
        pkt.write(sim::encodePktFile(xml));
        pkt.close();

        Lab l;
        l.topo.addAnnotation("box", 0, 0, 100, 100, "#3b82f6");
        QCOMPARE(l.topo.load(QUrl::fromLocalFile(pkt.fileName())), QString());
        QCOMPARE(l.topo.devices().size(), 3); // the cloud is kept as a placeholder
        QCOMPARE(l.topo.links().size(), 1);
        QCOMPARE(l.topo.annotations().size(), 0);
        QVERIFY(l.topo.imported());
        QVERIFY(!l.topo.dirty());
        QCOMPARE(l.topo.fileName(), QString("lab.pkt"));
        QVERIFY(!l.topo.needsNewName());
        QCOMPARE(l.topo.importWarnings().size(), 1);
        QCOMPARE(l.topo.importWarnings()[0], QString("Net is a Cloud-PT, which NetSim keeps but does not simulate yet"));
        DeviceObject *alice = qobject_cast<DeviceObject *>(l.topo.devices()[0]);
        QCOMPARE(alice->name(), QString("Alice"));
        QCOMPARE(alice->x(), 150.0);
        TerminalObject *t = qobject_cast<TerminalObject *>(alice->terminal());
        t->submit("ping 10.0.0.2");
        for (int i = 0; i < 400 && t->busy(); ++i)
            l.simulation.tick(16);
        QVERIFY(t->text().contains("Received = 4"));

        // Saving under another name writes the file there and clears the imported state.
        const QUrl saved = QUrl::fromLocalFile(dir.filePath("copy.pkt"));
        QCOMPARE(l.topo.save(saved), QString());
        QVERIFY(!l.topo.imported());
        QVERIFY(l.topo.importWarnings().isEmpty());
        QCOMPARE(l.topo.fileName(), QString("copy.pkt"));
        QCOMPARE(l.topo.load(saved), QString());
        QCOMPARE(l.topo.devices().size(), 3); // the cloud stays in the file it came from

        // A damaged .pkt is refused and nothing changes.
        QFile bad(dir.filePath("bad.pkt"));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write(sim::encodePktFile(xml).replace(40, 1, "Z"));
        bad.close();
        QTest::ignoreMessage(QtWarningMsg, "qUncompress: Input data is corrupted");
        QCOMPARE(l.topo.load(QUrl::fromLocalFile(bad.fileName())), QString("This is not a Packet Tracer file."));
        QCOMPARE(l.topo.devices().size(), 3);
        QCOMPARE(l.topo.fileName(), QString("copy.pkt"));
    }
    // ---- saving Packet Tracer files ----
    static QByteArray pktXml(const QString &version = "9.0.1.0858")
    {
        return ("<PACKETTRACER5><VERSION>" + version + "</VERSION><NETWORK><DEVICES>"
            "<DEVICE><ENGINE><TYPE model=\"PC-PT\">Pc</TYPE><NAME>Alice</NAME><SAVE_REF_ID>a</SAVE_REF_ID>"
            "<MODULE><PORT><IP>10.0.0.1</IP><SUBNET>255.255.255.0</SUBNET><PORT_DHCP_ENABLE>false</PORT_DHCP_ENABLE></PORT></MODULE>"
            "</ENGINE><WORKSPACE><LOGICAL><X>100</X><Y>120</Y></LOGICAL></WORKSPACE></DEVICE>"
            "<DEVICE><ENGINE><TYPE model=\"PC-PT\">Pc</TYPE><NAME>Bob</NAME><SAVE_REF_ID>b</SAVE_REF_ID>"
            "<MODULE><PORT><IP>10.0.0.2</IP><SUBNET>255.255.255.0</SUBNET><PORT_DHCP_ENABLE>false</PORT_DHCP_ENABLE></PORT></MODULE>"
            "</ENGINE><WORKSPACE><LOGICAL><X>300</X><Y>120</Y></LOGICAL></WORKSPACE></DEVICE>"
            "</DEVICES><LINKS><LINK><TYPE>eCopper</TYPE><CABLE><FROM>a</FROM><PORT>FastEthernet0</PORT><TO>b</TO>"
            "<PORT>FastEthernet0</PORT><TYPE>eCrossOver</TYPE></CABLE></LINK></LINKS></NETWORK></PACKETTRACER5>").toUtf8();
    }
    static QString writePkt(const QTemporaryDir &dir, const QString &name, const QByteArray &xml)
    {
        QFile f(dir.filePath(name));
        if (!f.open(QIODevice::WriteOnly))
            return {};
        f.write(sim::encodePktFile(xml));
        return f.fileName();
    }
    static QByteArray bytesOf(const QString &path)
    {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    static QByteArray xmlOf(const QString &path)
    {
        QByteArray xml;
        sim::decodePktFile(bytesOf(path), &xml);
        return xml;
    }
    void savesPacketTracerFilesBack()
    {
        QTemporaryDir dir;
        const QString path = writePkt(dir, "lab.pkt", pktXml());
        const QUrl url = QUrl::fromLocalFile(path);
        Lab l;
        QCOMPARE(l.topo.load(url), QString());
        QVERIFY(!l.topo.needsNewName());
        QCOMPARE(qobject_cast<DeviceObject *>(l.topo.devices()[0])->setName("Carol"), QString());
        QVERIFY(l.topo.dirty());
        QCOMPARE(l.topo.save(url), QString());
        QVERIFY(!l.topo.dirty());
        QCOMPARE(l.topo.fileName(), QString("lab.pkt"));
        const QByteArray first = xmlOf(path);
        QVERIFY(first.contains("Carol"));

        Lab m;
        QCOMPARE(m.topo.load(url), QString());
        QCOMPARE(qobject_cast<DeviceObject *>(m.topo.devices()[0])->name(), QString("Carol"));
        QVERIFY(!m.topo.dirty());

        // A second save without edits changes nothing.
        QCOMPARE(l.topo.save(url), QString());
        QCOMPARE(xmlOf(path), first);
    }
    // Packet Tracer files are the only format (design §9.2): any other name is refused.
    void savesOnlyPacketTracerFiles()
    {
        QTemporaryDir dir;
        const QString path = writePkt(dir, "lab.pkt", pktXml());
        Lab l;
        QCOMPARE(l.topo.load(QUrl::fromLocalFile(path)), QString());
        QVERIFY(!l.topo.needsNewName());
        for (const QString &name : {"lab.netsim.json", "lab.json", "lab.pka", "lab"}) {
            QCOMPARE(l.topo.save(QUrl::fromLocalFile(dir.filePath(name))), QString("NetSim saves Packet Tracer files (.pkt)"));
            QVERIFY(!QFileInfo::exists(dir.filePath(name)));
        }
        QCOMPARE(l.topo.fileName(), QString("lab.pkt"));
        QCOMPARE(l.topo.save(QUrl::fromLocalFile(dir.filePath("again.PKT"))), QString());
        QCOMPARE(l.topo.fileName(), QString("again.PKT"));
    }
    // A NetSim-made network is exported into the blank base document; from then on it is an
    // ordinary opened .pkt and later saves are incremental (design §9.1, Review Focus 2).
    void untitledNetworkSavesAsPkt()
    {
        QTemporaryDir dir;
        TopologyController topo;
        const int router = topo.addDevice("2911", 300, 100);
        const int pc = topo.addDevice("PC-PT", 100, 100);
        QCOMPARE(topo.connectDevices(router, pc), QString());
        QVERIFY(!topo.needsNewName());
        const QString path = dir.filePath("lab.pkt");
        QCOMPARE(topo.save(QUrl::fromLocalFile(path)), QString());
        QCOMPARE(topo.fileName(), QString("lab.pkt"));
        QVERIFY(!topo.dirty());
        const QByteArray first = xmlOf(path);
        QString parseError;
        const auto firstRoot = sim::ptxml::parse(first, &parseError);
        QVERIFY2(firstRoot, qPrintable(parseError));
        QCOMPARE(sim::ptConsistencyProblems(*firstRoot), QStringList());

        QCOMPARE(dev(topo, pc)->setName("Laptop Room"), QString());
        QCOMPARE(topo.save(QUrl::fromLocalFile(path)), QString());
        const QByteArray second = xmlOf(path);
        const auto secondRoot = sim::ptxml::parse(second, &parseError);
        QVERIFY2(secondRoot, qPrintable(parseError));
        const QStringList lines = sim::ptxml::diff(*firstRoot, *secondRoot);
        QVERIFY(!lines.isEmpty());
        for (const QString &line : lines)
            QVERIFY2(line.contains("NAME"), qPrintable(line));

        QCOMPARE(topo.save(QUrl::fromLocalFile(path)), QString()); // unedited: nothing changes
        QCOMPARE(xmlOf(path), second);

        Lab m;
        QCOMPARE(m.topo.load(QUrl::fromLocalFile(path)), QString());
        QCOMPARE(m.topo.devices().size(), 2);
        QCOMPARE(m.topo.links().size(), 1);
    }
    void onlyPacketTracerFilesOpen()
    {
        QTemporaryDir dir;
        QFile json(dir.filePath("x.json"));
        QVERIFY(json.open(QIODevice::WriteOnly));
        json.write(R"({"version":3,"devices":[],"links":[]})");
        json.close();
        QFile random(dir.filePath("y.pkt"));
        QVERIFY(random.open(QIODevice::WriteOnly));
        QByteArray noise(4096, Qt::Uninitialized);
        QRandomGenerator generator(19);
        for (char &c : noise)
            c = char(generator.bounded(256));
        random.write(noise);
        random.close();
        Lab l;
        const QString path = writePkt(dir, "lab.pkt", pktXml());
        QCOMPARE(l.topo.load(QUrl::fromLocalFile(path)), QString());
        QTest::ignoreMessage(QtWarningMsg, "qUncompress: Input data is corrupted"); // the random bytes
        for (const QString &file : {json.fileName(), random.fileName()}) {
            QCOMPARE(l.topo.load(QUrl::fromLocalFile(file)), QString("This is not a Packet Tracer file."));
            QCOMPARE(l.topo.devices().size(), 2);
            QCOMPARE(l.topo.fileName(), QString("lab.pkt"));
        }
    }
    // NETSIM_PT_LIBRARY names a folder without base.pkt: a network without a source document cannot
    // be saved, and nothing is written.
    void missingBaseRefuses()
    {
        QTemporaryDir empty, dir;
        const QByteArray before = qgetenv("NETSIM_PT_LIBRARY");
        qputenv("NETSIM_PT_LIBRARY", empty.path().toUtf8());
        TopologyController topo;
        qputenv("NETSIM_PT_LIBRARY", before);
        topo.addDevice("PC-PT", 0, 0);
        QCOMPARE(topo.save(QUrl::fromLocalFile(dir.filePath("lab.pkt"))),
                 QString("NetSim's blank Packet Tracer document is missing, so this network cannot be saved. "
                         "Reinstalling NetSim restores it."));
        QVERIFY(!QFileInfo::exists(dir.filePath("lab.pkt")));
        QVERIFY(topo.dirty());
        QCOMPARE(topo.fileName(), QString());
    }
    void examplesOpen()
    {
        TopologyController topo;
        QCOMPARE(topo.load(QUrl::fromLocalFile(QStringLiteral(NETSIM_SOURCE_DIR) + "/examples/three-routers.pkt")), QString());
        int routers = 0;
        for (QObject *object : topo.devices())
            routers += qobject_cast<DeviceObject *>(object)->kind() == "router";
        QCOMPARE(routers, 3);
        QCOMPARE(topo.devices().size(), 7);
        QCOMPARE(topo.links().size(), 6);
        QCOMPARE(topo.importWarnings(), QStringList());
    }
    // The template library takes over a second to load: it is loaded in the background two seconds
    // after start. Destroying the controller while it loads waits for the worker, and a save while
    // it loads waits for it.
    void preloadsTheLibrary()
    {
        QTemporaryDir dir;
        auto topo = std::make_unique<TopologyController>();
        auto other = std::make_unique<TopologyController>();
        QTest::qWait(1000);
        QVERIFY(!topo->library().loaded());
        QVERIFY(!other->library().loaded());
        QTest::qWait(1100); // both preloads have started
        other.reset();
        QTRY_VERIFY_WITH_TIMEOUT(topo->library().loaded(), 10000);
        topo->addDevice("PC-PT", 0, 0);
        QCOMPARE(topo->save(QUrl::fromLocalFile(dir.filePath("lab.pkt"))), QString());
    }
    void failedPacketTracerSavesLeaveTheFileAlone()
    {
        QTemporaryDir dir;
        // Bob's place in the physical view lies inside Alice's: deleting Alice would leave it pointing
        // nowhere, so the save is refused by the consistency check.
        QByteArray xml = pktXml();
        xml.replace("<X>100</X><Y>120</Y></LOGICAL>", "<X>100</X><Y>120</Y></LOGICAL><PHYSICAL>{a}</PHYSICAL>");
        xml.replace("<X>300</X><Y>120</Y></LOGICAL>", "<X>300</X><Y>120</Y></LOGICAL><PHYSICAL>{a},{b}</PHYSICAL>");
        xml.replace("</NETWORK>", "</NETWORK><PHYSICALWORKSPACE><NODE><NAME>Alice</NAME><UUID_STR>{a}</UUID_STR><CHILDREN>"
                                  "<NODE><NAME>Bob</NAME><UUID_STR>{b}</UUID_STR></NODE></CHILDREN></NODE></PHYSICALWORKSPACE>");
        QString parseError;
        const auto parsed = sim::ptxml::parse(xml, &parseError);
        QVERIFY2(parsed, qPrintable(parseError));
        QCOMPARE(sim::ptConsistencyProblems(*parsed), QStringList());
        const QString path = writePkt(dir, "lab.pkt", xml);
        const QByteArray original = bytesOf(path);
        Lab l;
        QCOMPARE(l.topo.load(QUrl::fromLocalFile(path)), QString());
        int alice = -1;
        for (const auto &d : l.topo.topology().devices())
            alice = d->name == "Alice" ? d->id() : alice;
        QVERIFY(alice >= 0);
        l.topo.removeDevice(alice);
        const QString error = l.topo.save(QUrl::fromLocalFile(path));
        QCOMPARE(error, QString("NetSim could not build a valid Packet Tracer file (Bob's place in the physical view points "
                                "nowhere). Nothing was saved. Please report this."));
        QCOMPARE(bytesOf(path), original);
        QVERIFY(l.topo.dirty());
        // A place that cannot be written to: a read-only directory; on Windows, where the read-only
        // flag does not stop new files in a directory, "inside" an ordinary file.
        QTemporaryDir ro;
#ifdef Q_OS_WIN
        QFile blocker(ro.filePath("blocker"));
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        blocker.close();
        const QString target = ro.filePath("blocker/x.pkt");
#else
        QFile::setPermissions(ro.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner);
        const QString target = ro.filePath("x.pkt");
#endif
        Lab m;
        QCOMPARE(m.topo.load(QUrl::fromLocalFile(path)), QString());
        const QString denied = m.topo.save(QUrl::fromLocalFile(target));
        QFile::setPermissions(ro.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
        QVERIFY(!denied.isEmpty());
        QVERIFY(!QFileInfo::exists(target));
        QCOMPARE(bytesOf(path), original);
    }
    // An older Packet Tracer file is imported as before and saved as a new Packet Tracer 9 file
    // under a new name (design §9.3); what NetSim cannot create is left out with a warning.
    void preNineFileSavesAsNewPkt()
    {
        QTemporaryDir dir;
        QByteArray xml = pktXml("7.3.1.0000");
        xml.replace("</DEVICES>", "<DEVICE><ENGINE><TYPE model=\"Cloud-PT\">Cloud</TYPE><NAME>Net</NAME>"
                                  "<SAVE_REF_ID>c</SAVE_REF_ID></ENGINE></DEVICE></DEVICES>");
        const QString path = writePkt(dir, "old.pkt", xml);
        const QByteArray original = bytesOf(path);
        Lab l;
        QSignalSpy fileSpy(&l.topo, &TopologyController::fileChanged);
        QCOMPARE(l.topo.load(QUrl::fromLocalFile(path)), QString());
        QVERIFY(fileSpy.count() > 0);
        QCOMPARE(l.topo.devices().size(), 3);
        // The notice is information, not something lost: it is not among the import warnings.
        const QString notice("This file is from Packet Tracer 7.3. NetSim saves it as a new Packet Tracer 9 file; Save asks "
                             "for a name. Parts NetSim cannot create are left out and listed when you save.");
        QCOMPARE(l.topo.importNotice(), notice);
        QCOMPARE(l.topo.importWarnings(), QStringList({"Net is a Cloud-PT, which NetSim keeps but does not simulate yet"}));
        QVERIFY(l.topo.needsNewName());
        QVERIFY(l.topo.imported());

        const QString saved = dir.filePath("new.pkt");
        QCOMPARE(l.topo.save(QUrl::fromLocalFile(saved)), QString());
        QVERIFY2(l.topo.saveWarnings().contains("Net (Cloud-PT) and its cables were left out of the saved file: "
                                                "NetSim cannot create this device in Packet Tracer files yet."),
                 qPrintable(l.topo.saveWarnings().join('\n')));
        QVERIFY(!l.topo.needsNewName());
        QVERIFY(l.topo.importNotice().isEmpty());
        QVERIFY(!l.topo.imported());
        QCOMPARE(l.topo.fileName(), QString("new.pkt"));
        QCOMPARE(l.topo.devices().size(), 3); // the cloud stays on the canvas for the session
        QCOMPARE(bytesOf(path), original);

        Lab m;
        QCOMPARE(m.topo.load(QUrl::fromLocalFile(saved)), QString());
        QVERIFY(!m.topo.needsNewName());
        QStringList names;
        for (QObject *object : m.topo.devices())
            names << qobject_cast<DeviceObject *>(object)->name();
        names.sort();
        QCOMPARE(names, QStringList({"Alice", "Bob"}));
        QCOMPARE(m.topo.links().size(), 1);
        m.topo.newFile();
        QVERIFY(!m.topo.needsNewName());
        QVERIFY(m.topo.importNotice().isEmpty());
    }
    // NetSim does not write activity files: an opened .pka is saved as a Packet Tracer network
    // (.pkt) under a new name, never back over the activity, and keeps its own XML like a .pkt.
    void activityFileSavesAsNewPkt()
    {
        QTemporaryDir dir;
        const QString path = writePkt(dir, "lab.pka", pktXml());
        const QByteArray original = bytesOf(path);
        Lab l;
        QCOMPARE(l.topo.load(QUrl::fromLocalFile(path)), QString());
        QCOMPARE(l.topo.devices().size(), 2);
        QVERIFY(l.topo.imported());
        QVERIFY(l.topo.needsNewName());
        QCOMPARE(l.topo.importNotice(), QString("This is a Packet Tracer activity. NetSim saves it as a Packet Tracer "
                                                "network (.pkt); Save asks for a name."));
        QCOMPARE(l.topo.importWarnings(), QStringList());
        QCOMPARE(l.topo.fileName(), QString("lab.pka"));

        const QString saved = dir.filePath("lab.pkt");
        QCOMPARE(l.topo.save(QUrl::fromLocalFile(saved)), QString());
        QVERIFY(!l.topo.needsNewName());
        QVERIFY(l.topo.importNotice().isEmpty());
        QCOMPARE(l.topo.fileName(), QString("lab.pkt"));
        QCOMPARE(bytesOf(path), original);
        QString diffError;
        // Saved from the activity's own XML, not from scratch: nothing differs but whitespace.
        QCOMPARE(sim::ptxml::diffPktFiles(bytesOf(path), bytesOf(saved), &diffError), QString());
        QCOMPARE(diffError, QString());

        Lab m;
        QCOMPARE(m.topo.load(QUrl::fromLocalFile(saved)), QString());
        QVERIFY(!m.topo.needsNewName());
        QVERIFY(m.topo.importNotice().isEmpty());
        QCOMPARE(m.topo.devices().size(), 2);
        QCOMPARE(m.topo.links().size(), 1);
    }
    void terminalHistoryAndHelp()
    {
        Lab l;
        const int r = l.topo.addDevice("router", 0, 0);
        TerminalObject *t = term(l.topo, r);
        QVERIFY(t->ios());
        QVERIFY(!term(l.topo, l.pc1)->ios());
        QCOMPARE(t->prompt(), QString("Router1>"));
        QSignalSpy state(t, &TerminalObject::stateChanged);
        t->submit("enable");
        QCOMPARE(t->prompt(), QString("Router1#"));
        QVERIFY(state.count() >= 1);
        t->submit("conf t");
        t->help("ho");
        QVERIFY(t->text().contains("Router1(config)#ho?\n  hostname "));
        QCOMPARE(t->complete("host"), QString("hostname "));
        t->submit("hostname Core");
        QCOMPARE(dev(l.topo, r)->name(), QString("Router1")); // the console changes the hostname only
        QCOMPARE(t->historyPrev(), QString("hostname Core"));
        QCOMPARE(t->historyPrev(), QString("conf t"));
        QCOMPARE(t->historyPrev(), QString("enable"));
        QCOMPARE(t->historyPrev(), QString("enable"));
        QCOMPARE(t->historyNext(), QString("conf t"));
        QCOMPARE(t->historyNext(), QString("hostname Core"));
        QCOMPARE(t->historyNext(), QString());
    }
    // A slot holding a module NetSim does not simulate (its ports are kept as ports NetSim does
    // not simulate) shows that module and offers Empty and the modules the slot takes, as Packet
    // Tracer does (design §7): removing or replacing it removes its kept ports.
    void unsimulatedModuleCanBeReplaced()
    {
        Lab l;
        const int r = l.topo.addDevice("router", 300, 100);
        sim::Device *router = l.topo.topology().device(r);
        router->addOtherPort("FastEthernet0/1/0", "eCopperFastEthernet", 1);
        router->unsimulatedModules.insert(1, "HWIC-4ESW");
        router->addOtherPort("FastEthernet0/2/0", "eCopperFastEthernet", 2); // a module whose id is not known
        const QVariantList offered = dev(l.topo, r)->moduleSlots();
        QCOMPARE(offered.size(), 4);
        QVERIFY(!offered[0].toMap()["unsimulated"].toBool());
        QVERIFY(!offered[0].toMap()["options"].toList().isEmpty());
        const QVariantMap kept = offered[1].toMap();
        QVERIFY(kept["unsimulated"].toBool());
        QCOMPARE(kept["module"].toString(), QString("HWIC-4ESW"));
        QCOMPARE(kept["moduleLabel"].toString(), QString("HWIC-4ESW (not simulated)"));
        QVERIFY(!kept["required"].toBool());
        QStringList options;
        for (const QVariant &option : kept["options"].toList())
            options << option.toMap()["id"].toString();
        QCOMPARE(options, QStringList({"HWIC-1GE-SFP", "HWIC-2T"}));
        const QVariantMap unknown = offered[2].toMap();
        QVERIFY(unknown["unsimulated"].toBool());
        QCOMPARE(unknown["module"].toString(), QString());
        QCOMPARE(unknown["moduleLabel"].toString(), QString("A module NetSim does not simulate"));
        QCOMPARE(unknown["options"].toList().size(), 2);

        QCOMPARE(dev(l.topo, r)->setModule(1, ""), QString());
        QVERIFY(!router->interface("FastEthernet0/1/0"));
        QCOMPARE(router->unsimulatedModule(1), QString());
        QVERIFY(!dev(l.topo, r)->moduleSlots()[1].toMap()["unsimulated"].toBool());
        QCOMPARE(dev(l.topo, r)->setModule(2, "HWIC-2T"), QString());
        QVERIFY(router->interface("Serial0/2/0"));
        QVERIFY(!router->interface("FastEthernet0/2/0"));
        QCOMPARE(router->unsimulatedModule(2), QString());
        QCOMPARE(router->moduleInSlot(2), QString("HWIC-2T"));
    }
    void placeholderDevicesAndCables()
    {
        QTemporaryDir dir;
        Lab l;
        const int r = l.topo.addDevice("router", 300, 100);
        sim::Topology &core = l.topo.topology();
        sim::PlaceholderDevice *cloud = core.addPlaceholder("Cloud", "Cloud-PT");
        cloud->addPort("Ethernet6", "eCopperFastEthernet");
        cloud->addPort("Console", "eConsole");
        sim::Device *router = core.device(r);
        sim::Interface &console = router->addOtherPort("Console", "eConsole");
        QVERIFY(core.connectPlaceholder(*cloud->interface("Console"), console, "eConsole", "eRollOver").ok);
        QVERIFY(core.connectPlaceholder(*cloud->interface("Ethernet6"), *router->interface("GigabitEthernet0/0"),
                                        "eCopper", "eStraightThrough").ok);
        const int id = cloud->id();

        DeviceObject *object = dev(l.topo, id);
        QVERIFY(object);
        QCOMPARE(object->kind(), QString("placeholder"));
        QCOMPARE(object->icon(), QString("placeholder"));
        QCOMPARE(object->model(), QString("Cloud-PT"));
        QCOMPARE(object->notSimulated(), QString("Not simulated yet: Cloud Cloud-PT"));
        QCOMPARE(dev(l.topo, l.pc1)->notSimulated(), QString());
        QVERIFY(!object->hasTerminal());
        QVERIFY(!object->canRoute() && !object->hasMacTable() && !object->hasVlans() && !object->hasDhcpServer());
        QCOMPARE(object->interfaces().size(), 2);
        QCOMPARE(object->interfaces()[0].toMap()["media"].toString(), QString("other"));
        QVERIFY(!object->interfaces()[0].toMap()["routable"].toBool());
        QVERIFY(!dev(l.topo, r)->interfaces().last().toMap()["routable"].toBool()); // the router's console
        QCOMPARE(object->setName("Internet"), QString());
        QCOMPARE(object->name(), QString("Internet"));
        object->setPosition(500, 60);
        QCOMPARE(object->x(), 500.0);

        // Never in the palette; the cable tool offers nothing for it.
        for (const QVariant &family : l.topo.catalog()) {
            for (const QVariant &model : family.toMap()["models"].toList())
                QVERIFY(model.toMap()["icon"].toString() != "placeholder");
        }
        for (const QVariant &cable : l.topo.cableTypes())
            QVERIFY(cable.toMap()["id"].toString() != "placeholder");
        QCOMPARE(l.topo.connectDevices(l.pc1, id), QString("Internet is not simulated yet: it cannot be cabled in NetSim"));
        QVERIFY(!l.topo.freePorts(r).contains("Console"));

        // Its cables are shown dashed and can be selected and removed, not changed.
        QCOMPARE(l.topo.links().size(), 4);
        QVariantMap link = l.topo.links()[2].toMap();
        QVERIFY(link["placeholder"].toBool());
        QCOMPARE(link["cable"].toString(), QString("placeholder"));
        QCOMPARE(link["ptMedium"].toString(), QString("eConsole"));
        QVERIFY(link["cableOk"].toBool());
        QVERIFY(!l.topo.links()[0].toMap()["placeholder"].toBool());
        QVERIFY(!l.topo.setLinkCable(link["linkId"].toInt(), "straight").isEmpty());
        QVERIFY(!l.topo.setLinkCable(link["linkId"].toInt(), "auto").isEmpty());
        QVERIFY(!l.topo.setLinkPort(link["linkId"].toInt(), id, "Ethernet6").isEmpty());
        QCOMPARE(l.topo.diagnostics(), QVariantList()); // not even "cabled but administratively down"

        // NetSim cannot create it in a Packet Tracer file: it is left out of the saved file with its
        // cables, and stays on the canvas for the session.
        const QUrl url = QUrl::fromLocalFile(dir.filePath("placeholder.pkt"));
        QCOMPARE(l.topo.save(url), QString());
        QVERIFY2(l.topo.saveWarnings().contains("Internet (Cloud-PT) and its cables were left out of the saved file: "
                                                "NetSim cannot create this device in Packet Tracer files yet."),
                 qPrintable(l.topo.saveWarnings().join('\n')));
        QCOMPARE(l.topo.links().size(), 4);
        QCOMPARE(dev(l.topo, id)->name(), QString("Internet"));
        QCOMPARE(dev(l.topo, id)->notSimulated(), QString("Not simulated yet: Cloud Cloud-PT"));
        Lab m;
        QCOMPARE(m.topo.load(url), QString());
        QCOMPARE(m.topo.devices().size(), 4);
        QCOMPARE(m.topo.links().size(), 2);

        l.topo.removeLink(l.topo.links()[2].toMap()["linkId"].toInt());
        QCOMPARE(l.topo.links().size(), 3);
        l.topo.removeDevice(id);
        QCOMPARE(l.topo.links().size(), 2);
        QCOMPARE(l.topo.devices().size(), 4);
    }
};

QTEST_GUILESS_MAIN(TestBridge)
#include "tst_bridge.moc"
