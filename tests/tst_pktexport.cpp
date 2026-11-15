#include "testutil.h"

#include "cli/iossession.h"
#include "core/multilayerswitch.h"
#include "core/pktdocument.h"
#include "core/pktexport.h"
#include "core/pktimport.h"
#include "core/ptxml.h"
#include "core/runningconfig.h"

#include <QFile>

using namespace sim;
using namespace testutil;

// ---- a small Packet Tracer document: an 1841, a 2950 and two PCs ----
// A PORT with the fields the writer owns, as Packet Tracer saves them.
static QString portXml(const QString &type, const QString &ip = {}, const QString &mask = {}, const QString &gateway = {},
                       bool dhcp = false, bool power = true)
{
    return QString("<PORT><TYPE>%1</TYPE><POWER>%6</POWER><MACADDRESS>0002.16AD.ED01</MACADDRESS>"
                   "<CLOCKRATE>2000000</CLOCKRATE><CLOCKRATEFLAG>false</CLOCKRATEFLAG><DESCRIPTION/>"
                   "<UP_METHOD>3</UP_METHOD><IP>%2</IP><SUBNET>%3</SUBNET><PORT_GATEWAY>%4</PORT_GATEWAY><PORT_DNS/>"
                   "<PORT_DHCP_ENABLE>%5</PORT_DHCP_ENABLE></PORT>")
        .arg(type, ip, mask, gateway, dhcp ? "true" : "false", power ? "true" : "false");
}
static QString moduleTreeXml(const QString &content)
{
    return "<MODULE><TYPE>eNonRemovableModule</TYPE><MODEL></MODEL>" + content + "</MODULE>";
}
static QString slotXml(const QString &slotType, const QString &model = {}, const QString &ports = {})
{
    if (model.isEmpty())
        return QString("<SLOT><TYPE>%1</TYPE></SLOT>").arg(slotType);
    return QString("<SLOT><TYPE>%1</TYPE><MODULE><TYPE>%1</TYPE><MODEL>%2</MODEL>%3</MODULE></SLOT>").arg(slotType, model, ports);
}
// The two card slots inside the chassis, then Fa0/0 and Fa0/1, as Packet Tracer saves an 1841.
static QString tree1841()
{
    const QString down = portXml("eSmartSerial", {}, {}, {}, false, false);
    const QString wic2t = slotXml("eInterfaceCard", "WIC-2T", down + down);
    return moduleTreeXml(QString("<SLOT><TYPE>eNonRemovableModule</TYPE><MODULE><TYPE>eNonRemovableModule</TYPE>"
                                 "<MODEL></MODEL>%1%2%3%4</MODULE></SLOT>")
                             .arg(wic2t, slotXml("eInterfaceCard"), portXml("eCopperFastEthernet", "10.0.0.1", "255.255.255.0"),
                                  portXml("eCopperFastEthernet", {}, {}, {}, false, false)));
}
static QString configXml(const QStringList &lines)
{
    QString xml = "<RUNNINGCONFIG>";
    for (const QString &line : lines)
        xml += "<LINE>" + line.toHtmlEscaped() + "</LINE>";
    return xml + "</RUNNINGCONFIG>";
}
static QString vlansXml(const QString &extra = {})
{
    return "<VLANS><VLAN number=\"1\" rspan=\"0\" name=\"default\"/>" + extra
           + "<VLAN number=\"1002\" rspan=\"0\" name=\"fddi-default\"/><VLAN number=\"1003\" rspan=\"0\" name=\"token-ring-default\"/>"
             "<VLAN number=\"1004\" rspan=\"0\" name=\"fddinet-default\"/><VLAN number=\"1005\" rspan=\"0\" name=\"trnet-default\"/>"
             "</VLANS>";
}
static QString deviceXml(const QString &type, const QString &model, const QString &name, const QString &ref, const QString &uuid,
                         const QString &x, const QString &y, const QString &engine, const QString &cluster = "1-1")
{
    return QString("<DEVICE><ENGINE><TYPE customModel=\"\" model=\"%2\">%1</TYPE><NAME translate=\"true\">%3</NAME>"
                   "<SAVE_REF_ID>%4</SAVE_REF_ID>%8</ENGINE><WORKSPACE><LOGICAL><X>%6</X><Y>%7</Y>"
                   "<DEV_ADDR>4237498880</DEV_ADDR><DEVCLUSTERID>%9</DEVCLUSTERID></LOGICAL>"
                   "<PHYSICAL>{city},{office},%5</PHYSICAL></WORKSPACE></DEVICE>")
        .arg(type, model, name, ref, uuid, x, y, engine, cluster);
}
static QString pcXml(const QString &name, const QString &ref, const QString &uuid, const QString &x, const QString &address,
                     const QString &cluster = "1-1", const QString &gateway = "10.0.0.1", bool dhcp = false)
{
    const QString card = slotXml("ePtHostModule", "PT-HOST-NM-1CFE",
                                 portXml("eCopperFastEthernet", address, "255.255.255.0", gateway, dhcp));
    return deviceXml("Pc", "PC-PT", name, ref, uuid, x, "200",
                     moduleTreeXml(card) + QString("<SYS_NAME>PC</SYS_NAME><GATEWAY>%1</GATEWAY>").arg(gateway), cluster);
}
static QString nodeXml(const QString &name, const QString &uuid, const QString &children = {})
{
    return QString("<NODE><X>86</X><Y>215</Y><TYPE>6</TYPE><NAME translate=\"true\">%1</NAME><CHILDREN>%3</CHILDREN>"
                   "<UUID_STR>%2</UUID_STR></NODE>")
        .arg(name, uuid, children);
}
static QString linkXml(const QString &from, const QString &fromPort, const QString &to, const QString &toPort)
{
    return QString("<LINK><TYPE>eCopper</TYPE><CABLE><FROM>%1</FROM><PORT>%2</PORT><TO>%3</TO><PORT>%4</PORT>"
                   "<TYPE>eStraightThrough</TYPE></CABLE></LINK>")
        .arg(from, fromPort, to, toPort);
}
static QByteArray fixture()
{
    const QStringList router = {"!", "version 12.4", "hostname Router", "!",
                                "interface FastEthernet0/0", " ip address 10.0.0.1 255.255.255.0", " duplex auto", "!",
                                "interface FastEthernet0/1", " no ip address", " shutdown", "!",
                                "interface Serial0/0/0", " no ip address", " shutdown", "!",
                                "interface Serial0/0/1", " no ip address", " shutdown", "!",
                                "interface Vlan1", " no ip address", " shutdown", "!",
                                "ip dhcp excluded-address 10.0.0.1 10.0.0.9", "!",
                                "ip dhcp pool LAN", " network 10.0.0.0 255.255.255.0", " default-router 10.0.0.1", "!",
                                "line con 0", "!", "end"};
    const QStringList sw = {"hostname Switch", "!", "interface FastEthernet0/1", "!", "interface FastEthernet0/2", "!",
                            "interface FastEthernet0/3", "!", "interface Vlan1", " no ip address", " shutdown", "!", "end"};
    const QString devices =
        deviceXml("Router", "1841", "Gateway", "r", "{router}", "300", "100.5",
                  tree1841() + "<SYS_NAME>Router</SYS_NAME>" + configXml(router) + vlansXml())
        + deviceXml("Switch", "2950-24", "Floor", "s", "{switch}", "300", "150",
                    "<SYS_NAME>Switch</SYS_NAME>" + configXml(sw) + vlansXml("<VLAN number=\"30\" rspan=\"0\" name=\"Lab\"/>"))
        + pcXml("PC0", "p0", "{pc0}", "100", "10.0.0.5")
        + pcXml("PC1", "p1", "{pc1}", "413.5", "10.0.0.6", "2-{cluster}#2")
        // A DHCP computer: the file holds what its last lease gave it.
        + pcXml("Lease", "p2", "{pc2}", "500", "169.254.20.141", "1-1", "192.168.0.1", true);
    const QString links = linkXml("r", "FastEthernet0/0", "s", "FastEthernet0/1") + linkXml("p0", "FastEthernet0", "s", "FastEthernet0/2")
                          + linkXml("p1", "FastEthernet0", "s", "FastEthernet0/3");
    const QString physical = "<PHYSICALWORKSPACE>"
                             + nodeXml("Intercity", "{city}",
                                       nodeXml("Home City", "{office}",
                                               nodeXml("Gateway", "{router}") + nodeXml("Floor", "{switch}")
                                                   + nodeXml("PC0", "{pc0}") + nodeXml("PC1", "{pc1}")
                                                   + nodeXml("Lease", "{pc2}")))
                             + "</PHYSICALWORKSPACE>";
    return QString("<PACKETTRACER5><VERSION>9.0.1.0858</VERSION><NETWORK><DEVICES>%1</DEVICES><LINKS>%2</LINKS></NETWORK>%3"
                   "<CLUSTERS><ROOTCLUSTER><NAME translate=\"true\">Root</NAME><CLUSTERID>1-1</CLUSTERID></ROOTCLUSTER>"
                   "</CLUSTERS><EXT_PORT_MGR><CONTEXT><PORT_TYPE>NETCON</PORT_TYPE><DEV_NAME>Gateway</DEV_NAME>"
                   "<PORT>58000</PORT><ENABLED>NO</ENABLED></CONTEXT><CONTEXT><PORT_TYPE>NETCON</PORT_TYPE>"
                   "<DEV_NAME>Floor</DEV_NAME><PORT>58001</PORT><ENABLED>NO</ENABLED></CONTEXT></EXT_PORT_MGR></PACKETTRACER5>")
        .arg(devices, links, physical)
        .toUtf8();
}

// The fixture imported, ready to be edited and exported.
struct Opened {
    Topology t;
    PktImport import;
    std::unique_ptr<ptxml::Element> original;
    Router *router = nullptr;
    Switch *sw = nullptr;
    Pc *pc0 = nullptr;
    Pc *pc1 = nullptr;
    Pc *lease = nullptr;
    explicit Opened(const QByteArray &xml = fixture())
    {
        import = importPacketTracerXml(xml, t);
        QString error;
        original = ptxml::parse(xml, &error);
        for (const auto &d : t.devices()) {
            if (d->name == "Gateway")
                router = dynamic_cast<Router *>(d.get());
            else if (d->name == "Floor")
                sw = dynamic_cast<Switch *>(d.get());
            else if (d->name == "PC0")
                pc0 = dynamic_cast<Pc *>(d.get());
            else if (d->name == "PC1")
                pc1 = dynamic_cast<Pc *>(d.get());
            else if (d->name == "Lease")
                lease = dynamic_cast<Pc *>(d.get());
        }
    }
    // Exports and returns the diff to the original document.
    QStringList save(PktExport *out = nullptr)
    {
        PktExport saved = exportPacketTracer(t, *import.document);
        if (!saved.result.ok)
            return {"export failed: " + saved.result.error};
        QString error;
        const std::unique_ptr<ptxml::Element> written = ptxml::parse(saved.xml, &error);
        if (!written)
            return {"unreadable: " + error};
        const QStringList lines = ptxml::diff(*original, *written);
        if (out)
            *out = std::move(saved);
        return lines;
    }
};

static ptxml::Element *deviceElement(const PktExport &saved, const QString &ref) { return saved.document->device(ref); }
static ptxml::Element *nodeNamed(const ptxml::Element &root, const QString &uuid)
{
    std::vector<const ptxml::Element *> pending{&root};
    while (!pending.empty()) {
        const ptxml::Element *e = pending.back();
        pending.pop_back();
        if (e->name == u"NODE" && e->textOf(u"UUID_STR") == uuid)
            return const_cast<ptxml::Element *>(e);
        for (const auto &c : e->children)
            pending.push_back(c.get());
    }
    return nullptr;
}
static ptxml::Element *pcPort(const PktExport &saved, const QString &ref) { return deviceElement(saved, ref)->child(u"ENGINE")->find(u"PORT"); }
static QStringList vlanNumbers(const ptxml::Element &device)
{
    QStringList numbers;
    for (const ptxml::Element *v : device.child(u"ENGINE")->child(u"VLANS")->all(u"VLAN"))
        numbers << v->attribute(u"number") + ":" + v->attribute(u"name");
    return numbers;
}

class TestPktExport : public QObject {
    Q_OBJECT
private slots:
    void importerKeepsOwnedState()
    {
        Opened o;
        QVERIFY2(o.import.result.ok, qPrintable(o.import.result.error));
        QVERIFY(o.router && o.sw && o.pc0 && o.pc1);
        const PktDocument &doc = *o.import.document;
        QCOMPARE(doc.snapshot.size(), qsizetype(o.t.devices().size()));
        const OwnedState pc = doc.snapshot.value(o.pc0->id());
        QCOMPARE(pc.name, QString("PC0"));
        QCOMPARE(pc.hostname, QString()); // a computer has no IOS hostname
        QCOMPARE(pc.x, 150.0);
        QCOMPARE(pc.ports.size(), size_t(1));
        QCOMPARE(pc.ports[0].name, QString("FastEthernet0"));
        QCOMPARE(pc.ports[0].ip, QString("10.0.0.5"));
        QCOMPARE(pc.ports[0].subnet, QString("255.255.255.0"));
        QCOMPARE(pc.ports[0].gateway, QString("10.0.0.1"));
        const OwnedState router = doc.snapshot.value(o.router->id());
        QCOMPARE(router.hostname, QString("Router"));
        QCOMPARE(router.ports.size(), size_t(4)); // Fa0/0, Fa0/1, Se0/0/0, Se0/0/1
        QCOMPARE(router.ports[0].ip, QString("10.0.0.1"));
        QVERIFY(!router.ports[1].power);
        QCOMPARE(doc.snapshot.value(o.sw->id()).vlans, (QMap<int, QString>{{30, "Lab"}}));
    }
    void ownedConfigLeavesKeptLinesOut()
    {
        Opened o;
        const std::vector<ConfigBlock> config = ownedRunningConfig(*o.router);
        QVERIFY(!config.empty());
        QCOMPARE(config[0].header, QString());
        QVERIFY(config[0].lines.contains("hostname Router"));
        QVERIFY(config[0].lines.contains("ip dhcp excluded-address 10.0.0.1 10.0.0.9"));
        QVERIFY(!config[0].lines.contains("line con 0"));
        QStringList headers;
        for (const ConfigBlock &block : config) {
            headers << block.header;
            if (block.header == "interface FastEthernet0/0")
                QCOMPARE(block.lines, QStringList({" ip address 10.0.0.1 255.255.255.0"})); // no " duplex auto"
            if (block.header == "ip dhcp pool LAN")
                QCOMPARE(block.lines, QStringList({" network 10.0.0.0 255.255.255.0", " default-router 10.0.0.1"}));
        }
        QCOMPARE(headers, QStringList({"", "ip dhcp pool LAN", "interface FastEthernet0/0", "interface FastEthernet0/1",
                                       "interface Serial0/0/0", "interface Serial0/0/1"})); // the router's Vlan1 is kept text
        const QString text = runningConfigText(*o.router);
        QVERIFY(text.contains("interface FastEthernet0/0\n ip address 10.0.0.1 255.255.255.0\n duplex auto\n!\n"));
        QVERIFY(text.contains("interface Vlan1\n"));
        QVERIFY(text.endsWith("end\n"));
    }
    // Review Focus 1.
    void noEditSaveIsIdentical()
    {
        Opened o;
        o.t.sim().runUntilIdle();
        PktExport saved;
        QCOMPARE(o.save(&saved), QStringList());
        QVERIFY(saved.document);
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(ptxml::diff(*o.original, *saved.document->root), QStringList());
        QCOMPARE(saved.document->snapshot.size(), o.import.document->snapshot.size());
    }
    void writesRenamesAndMoves()
    {
        Opened o;
        o.pc0->name = "Büro & Lager";
        o.pc0->x += 30;
        o.pc0->y -= 15;
        PktExport saved;
        const QStringList diff = o.save(&saved);
        QCOMPARE(diff.size(), 4);
        const ptxml::Element *device = deviceElement(saved, "p0");
        QCOMPARE(device->child(u"ENGINE")->textOf(u"NAME"), QString("Büro & Lager"));
        QCOMPARE(device->child(u"ENGINE")->child(u"NAME")->attribute(u"translate"), QString("true"));
        QCOMPARE(nodeNamed(*saved.document->root, "{pc0}")->textOf(u"NAME"), QString("Büro & Lager"));
        QCOMPARE(device->child(u"WORKSPACE")->child(u"LOGICAL")->textOf(u"X"), QString("120"));
        QCOMPARE(device->child(u"WORKSPACE")->child(u"LOGICAL")->textOf(u"Y"), QString("190"));
        QVERIFY(saved.xml.contains("Büro &amp; Lager"));
        // The updated document is the new snapshot: saving it again changes nothing more.
        PktExport again = exportPacketTracer(o.t, *saved.document);
        QCOMPARE(ptxml::diff(*saved.document->root, *again.document->root), QStringList());
    }
    void renameReachesExternalPortContexts()
    {
        Opened o;
        o.router->name = "Edge";
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 3);
        QCOMPARE(saved.document->root->child(u"EXT_PORT_MGR")->child(u"CONTEXT")->textOf(u"DEV_NAME"), QString("Edge"));
        QCOMPARE(nodeNamed(*saved.document->root, "{router}")->textOf(u"NAME"), QString("Edge"));
        QCOMPARE(deviceElement(saved, "r")->child(u"ENGINE")->textOf(u"SYS_NAME"), QString("Router")); // the hostname did not change
    }
    void devicesInClustersKeepTheirPosition()
    {
        Opened o;
        o.pc1->x += 30;
        QCOMPARE(o.save(), QStringList());
    }
    void writesAddresses()
    {
        Opened o;
        QVERIFY(o.pc0->setAddress(ip("192.168.5.5"), 16).ok);
        QVERIFY(o.pc0->setGateway(ip("192.168.5.1")).ok);
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 4);
        const ptxml::Element *port = pcPort(saved, "p0");
        QCOMPARE(port->textOf(u"IP"), QString("192.168.5.5"));
        QCOMPARE(port->textOf(u"SUBNET"), QString("255.255.0.0"));
        QCOMPARE(port->textOf(u"PORT_GATEWAY"), QString("192.168.5.1"));
        QCOMPARE(deviceElement(saved, "p0")->child(u"ENGINE")->textOf(u"GATEWAY"), QString("192.168.5.1"));
    }
    void writesPortFields()
    {
        Opened o;
        Interface *serial = o.router->interface("Serial0/0/0");
        QVERIFY(o.router->setInterfaceAddress(*serial, ip("10.1.1.1"), 30).ok);
        o.router->setAdminUp(*serial, true);
        serial->description = "to ISP";
        serial->clockRate = 64000;
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 6);
        const ptxml::Element *port = deviceElement(saved, "r")->child(u"ENGINE")->find(u"PORT"); // card ports come first
        QCOMPARE(port->textOf(u"IP"), QString("10.1.1.1"));
        QCOMPARE(port->textOf(u"SUBNET"), QString("255.255.255.252"));
        QCOMPARE(port->textOf(u"POWER"), QString("true"));
        QCOMPARE(port->textOf(u"DESCRIPTION"), QString("to ISP"));
        QCOMPARE(port->textOf(u"CLOCKRATEFLAG"), QString("true"));
        QCOMPARE(port->textOf(u"CLOCKRATE"), QString("64000"));
        QCOMPARE(port->textOf(u"PORT_GATEWAY"), QString()); // a router port has no gateway
        QCOMPARE(saved.warnings, QStringList());
    }
    // Review Focus 3.
    void doesNotWriteLeases()
    {
        Opened o;
        o.pc0->setDhcpEnabled(true);
        o.t.sim().runUntilIdle();
        QCOMPARE(o.pc0->nic().address, ip("10.0.0.10"));
        QCOMPARE(ownedState(*o.pc0).ports[0].ip, QString());
        QVERIFY(ownedState(*o.pc0).ports[0].dhcp);
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 1);
        const ptxml::Element *port = pcPort(saved, "p0");
        QCOMPARE(port->textOf(u"PORT_DHCP_ENABLE"), QString("true"));
        QCOMPARE(port->textOf(u"IP"), QString("10.0.0.5"));
        QVERIFY(!saved.xml.contains("10.0.0.10"));
    }
    void writesHostnameToSysName()
    {
        Opened o;
        IosSession s(*o.router);
        for (const char *line : {"enable", "configure terminal", "hostname R1", "end"})
            s.execute(line);
        QCOMPARE(o.router->hostname, QString("R1"));
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 1); // the running-config is Task 11's
        QCOMPARE(deviceElement(saved, "r")->child(u"ENGINE")->textOf(u"SYS_NAME"), QString("R1"));
        QCOMPARE(deviceElement(saved, "r")->child(u"ENGINE")->textOf(u"NAME"), QString("Gateway"));
    }
    void writesVlanDatabase()
    {
        Opened o;
        QVERIFY(o.sw->createVlan(10, "Sales").ok);
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 1);
        const ptxml::Element *device = deviceElement(saved, "s");
        QCOMPARE(vlanNumbers(*device), QStringList({"1:default", "10:Sales", "30:Lab", "1002:fddi-default", "1003:token-ring-default",
                                                    "1004:fddinet-default", "1005:trnet-default"}));
        const ptxml::Element *added = device->child(u"ENGINE")->child(u"VLANS")->all(u"VLAN")[1];
        QCOMPARE(added->attribute(u"rspan"), QString("0"));
    }
    void renamesAndRemovesVlans()
    {
        {
            Opened o;
            QVERIFY(o.sw->createVlan(30, "Labor").ok);
            PktExport saved;
            QCOMPARE(o.save(&saved).size(), 1);
            QVERIFY(vlanNumbers(*deviceElement(saved, "s")).contains("30:Labor"));
        }
        {
            Opened o;
            QVERIFY(o.sw->removeVlan(30).ok);
            PktExport saved;
            QCOMPARE(o.save(&saved).size(), 1);
            QCOMPARE(vlanNumbers(*deviceElement(saved, "s")),
                     QStringList({"1:default", "1002:fddi-default", "1003:token-ring-default", "1004:fddinet-default",
                                  "1005:trnet-default"}));
        }
    }
    // A computer that stops using DHCP: the file's address and gateway were the lease's.
    void leavingDhcpClearsTheLease()
    {
        Opened o;
        QVERIFY(o.lease && o.lease->dhcpEnabled());
        QVERIFY(ownedState(*o.lease).ports[0].dhcp);
        o.lease->setDhcpEnabled(false);
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 5);
        const ptxml::Element *port = pcPort(saved, "p2");
        QCOMPARE(port->textOf(u"PORT_DHCP_ENABLE"), QString("false"));
        QCOMPARE(port->textOf(u"IP"), QString());
        QCOMPARE(port->textOf(u"SUBNET"), QString());
        QCOMPARE(port->textOf(u"PORT_GATEWAY"), QString());
        QCOMPARE(deviceElement(saved, "p2")->child(u"ENGINE")->textOf(u"GATEWAY"), QString());

        Topology again;
        QVERIFY(importPacketTracerXml(saved.xml, again).result.ok);
        Pc *reopened = nullptr;
        for (const auto &d : again.devices()) {
            if (d->name == "Lease")
                reopened = dynamic_cast<Pc *>(d.get());
        }
        QVERIFY(reopened);
        QVERIFY(!reopened->dhcpEnabled());
        QVERIFY(!reopened->nic().hasAddress);
        QVERIFY(!reopened->hasGateway);
    }
    void leavingDhcpWritesTheNewAddress()
    {
        Opened o;
        o.lease->setDhcpEnabled(false);
        QVERIFY(o.lease->setAddress(ip("10.0.0.7"), 24).ok);
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 4); // DHCP flag, IP, PORT_GATEWAY, GATEWAY (the mask is the same)
        QCOMPARE(pcPort(saved, "p2")->textOf(u"IP"), QString("10.0.0.7"));
        QCOMPARE(pcPort(saved, "p2")->textOf(u"SUBNET"), QString("255.255.255.0"));
    }
    // An edit the file has no place for is reported on every save, not only the first.
    void unsavedChangesAreReportedAgain()
    {
        Opened o;
        o.sw->interface("FastEthernet0/1")->description = "uplink"; // the 2950 has no module tree: no PORT to name
        PktExport saved;
        QCOMPARE(o.save(&saved), QStringList());
        const QStringList expected = {"Floor: the file has no place for FastEthernet0/1's settings; that change is not saved"};
        QCOMPARE(saved.warnings, expected);
        const PktExport again = exportPacketTracer(o.t, *saved.document);
        QCOMPARE(again.warnings, expected);
    }
    void swappedNamesSwapEverywhere()
    {
        Opened o;
        o.router->name = "Floor";
        o.sw->name = "Gateway";
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 6);
        QStringList contexts;
        for (const ptxml::Element *c : saved.document->root->child(u"EXT_PORT_MGR")->all(u"CONTEXT"))
            contexts << c->textOf(u"DEV_NAME") + ":" + c->textOf(u"PORT");
        QCOMPARE(contexts, QStringList({"Floor:58000", "Gateway:58001"}));
        QCOMPARE(nodeNamed(*saved.document->root, "{router}")->textOf(u"NAME"), QString("Floor"));
        QCOMPARE(nodeNamed(*saved.document->root, "{switch}")->textOf(u"NAME"), QString("Gateway"));
    }
    // Optional: PKT_SAMPLE names a real Packet Tracer file (or its decoded XML); a save without
    // edits must not change it.
    void realFileSavesUnchanged()
    {
        const QByteArray path = qgetenv("PKT_SAMPLE");
        if (path.isEmpty())
            QSKIP("PKT_SAMPLE not set");
        QFile file(QString::fromLocal8Bit(path));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray data = file.readAll();
        Topology t;
        const PktImport import = data.trimmed().startsWith('<') ? importPacketTracerXml(data, t) : importPacketTracerFile(data, t);
        QVERIFY2(import.result.ok, qPrintable(import.result.error));
        t.sim().runUntilIdle();
        const PktExport saved = exportPacketTracer(t, *import.document);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QString error;
        const auto written = ptxml::parse(saved.xml, &error);
        QVERIFY2(written, qPrintable(error));
        const QStringList diff = ptxml::diff(*import.document->root, *written);
        qInfo() << "devices" << t.devices().size() << "diff lines" << diff.size();
        for (const QString &line : diff.mid(0, 20))
            qInfo().noquote() << " " << line;
        QCOMPARE(diff, QStringList());
    }
};

QTEST_APPLESS_MAIN(TestPktExport)
#include "tst_pktexport.moc"
