#include "testutil.h"

#include "cli/iossession.h"
#include "core/catalog.h"
#include "core/multilayerswitch.h"
#include "core/pktcheck.h"
#include "core/pktclone.h"
#include "core/pktdocument.h"
#include "core/pktexport.h"
#include "core/pktfile.h"
#include "core/pktimport.h"
#include "core/pktlibrary.h"
#include "core/pktports.h"
#include "core/placeholder.h"
#include "core/ptxml.h"
#include "core/runningconfig.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>
#include <QTemporaryDir>
#include <tuple>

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
static QString tree1841(const QString &slot1 = slotXml("eInterfaceCard"))
{
    const QString down = portXml("eSmartSerial", {}, {}, {}, false, false);
    const QString wic2t = slotXml("eInterfaceCard", "WIC-2T", down + down);
    return moduleTreeXml(QString("<SLOT><TYPE>eNonRemovableModule</TYPE><MODULE><TYPE>eNonRemovableModule</TYPE>"
                                 "<MODEL></MODEL>%1%2%3%4</MODULE></SLOT>")
                             .arg(wic2t, slot1, portXml("eCopperFastEthernet", "10.0.0.1", "255.255.255.0"),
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
                   "<GEO_VIEW_COLOR>#6ba72e</GEO_VIEW_COLOR><TYPE>eStraightThrough</TYPE></CABLE></LINK>")
        .arg(from, fromPort, to, toPort);
}
static QStringList plainRouter()
{
    return {"!", "version 12.4", "hostname Router", "!",
                                "interface FastEthernet0/0", " ip address 10.0.0.1 255.255.255.0", " duplex auto", "!",
                                "interface FastEthernet0/1", " no ip address", " shutdown", "!",
                                "interface Serial0/0/0", " no ip address", " shutdown", "!",
                                "interface Serial0/0/1", " no ip address", " shutdown", "!",
                                "interface Vlan1", " no ip address", " shutdown", "!",
                                "ip dhcp excluded-address 10.0.0.1 10.0.0.9", "!",
                                "ip dhcp pool LAN", " network 10.0.0.0 255.255.255.0", " default-router 10.0.0.1", "!",
                                "line con 0", "!", "end"};
}
// An 1841 as Packet Tracer saves one with a subinterface, NAT, routes and a pool with a line
// NetSim does not know.
static QStringList natRouter()
{
    return {"!", "version 12.4", "no service password-encryption", "!", "hostname Router", "!",
            "ip dhcp excluded-address 10.0.0.1 10.0.0.9", "!",
            "ip dhcp pool LAN", " network 10.0.0.0 255.255.255.0", " default-router 10.0.0.1", " domain-name lab.local", "!",
            "ip cef", "!",
            "interface FastEthernet0/0", " ip address 10.0.0.1 255.255.255.0", " ip nat inside", " duplex auto", " speed auto", "!",
            "interface FastEthernet0/0.10", " encapsulation dot1Q 10", " ip address 10.10.0.1 255.255.255.0", "!",
            "interface FastEthernet0/1", " no ip address", " duplex auto", " speed auto", " shutdown", "!",
            "interface Serial0/0/0", " no ip address", " shutdown", "!",
            "interface Serial0/0/1", " no ip address", " shutdown", "!",
            "interface Vlan1", " no ip address", " shutdown", "!",
            "router rip", "!",
            "ip nat inside source list 1 interface Serial0/0/0 overload",
            "ip classless",
            "ip route 192.168.1.0 255.255.255.0 10.0.0.2",
            "ip route 192.168.2.0 255.255.255.0 10.0.0.3 ", // Packet Tracer ends routes with a space
            "!", "ip flow-export version 9", "!", "access-list 1 permit 10.0.0.0 0.0.0.255", "!",
            "line con 0", "!", "line vty 0 4", " login", "!", "end"};
}
// More of a document: DEVICEs, LINKs and NODEs (in the office) added to the fixture's, and
// elements added to the root.
struct Extras {
    QString devices, links, nodes, root;
};
static QByteArray fixture(const QStringList &router = plainRouter(), const Extras &extras = {})
{
    const QStringList sw = {"hostname Switch", "!", "interface FastEthernet0/1", "!", "interface FastEthernet0/2", "!",
                            "interface FastEthernet0/3", "!", "interface Vlan1", " no ip address", " shutdown", "!", "end"};
    const QString devices =
        deviceXml("Router", "1841", "Gateway", "r", "{router}", "300", "100.5",
                  tree1841() + "<SYS_NAME>Router</SYS_NAME>" + configXml(router)
                      + QString(configXml(router)).replace("RUNNINGCONFIG", "STARTUPCONFIG") + vlansXml())
        + deviceXml("Switch", "2950-24", "Floor", "s", "{switch}", "300", "150",
                    "<SYS_NAME>Switch</SYS_NAME>" + configXml(sw) + vlansXml("<VLAN number=\"30\" rspan=\"0\" name=\"Lab\"/>"))
        + pcXml("PC0", "p0", "{pc0}", "100", "10.0.0.5")
        + pcXml("PC1", "p1", "{pc1}", "413.5", "10.0.0.6", "2-{cluster}#2")
        // A DHCP computer: the file holds what its last lease gave it.
        + pcXml("Lease", "p2", "{pc2}", "500", "169.254.20.141", "1-1", "192.168.0.1", true) + extras.devices;
    const QString links = linkXml("r", "FastEthernet0/0", "s", "FastEthernet0/1") + linkXml("p0", "FastEthernet0", "s", "FastEthernet0/2")
                          + linkXml("p1", "FastEthernet0", "s", "FastEthernet0/3") + extras.links;
    const QString physical = "<PHYSICALWORKSPACE>"
                             + nodeXml("Intercity", "{city}",
                                       nodeXml("Home City", "{office}",
                                               nodeXml("Gateway", "{router}") + nodeXml("Floor", "{switch}")
                                                   + nodeXml("PC0", "{pc0}") + nodeXml("PC1", "{pc1}")
                                                   + nodeXml("Lease", "{pc2}") + extras.nodes))
                             + "</PHYSICALWORKSPACE>" + extras.root;
    return QString("<PACKETTRACER5><VERSION>9.0.1.0858</VERSION><NETWORK><DEVICES>%1</DEVICES><LINKS>%2</LINKS></NETWORK>%3"
                   "<CLUSTERS><ROOTCLUSTER><NAME translate=\"true\">Root</NAME><CLUSTERID>1-1</CLUSTERID></ROOTCLUSTER>"
                   "</CLUSTERS><EXT_PORT_MGR><CONTEXT><PORT_TYPE>NETCON</PORT_TYPE><DEV_NAME>Gateway</DEV_NAME>"
                   "<PORT>58000</PORT><ENABLED>NO</ENABLED></CONTEXT><CONTEXT><PORT_TYPE>NETCON</PORT_TYPE>"
                   "<DEV_NAME>Floor</DEV_NAME><PORT>58001</PORT><ENABLED>NO</ENABLED></CONTEXT></EXT_PORT_MGR></PACKETTRACER5>")
        .arg(devices, links, physical)
        .toUtf8();
}

// A second 1841 ("Branch", serial to the router), a power distribution device NetSim does not
// show, a console cable from PC0 to the router, a cable from the power distribution device to
// the router, geographic lines and a scenario with PDUs naming the router.
static Extras moreAroundTheRouter()
{
    Extras e;
    e.devices = QString(deviceXml("Router", "1841", "Branch", "r2", "{router2}", "600", "100", tree1841() + "<SYS_NAME>Branch</SYS_NAME>"))
                    .replace("<DEV_ADDR>4237498880</DEV_ADDR>", "<DEV_ADDR>4237500000</DEV_ADDR>")
                + deviceXml("Power Distribution Device", "Power Distribution Device", "PD0", "pd", "{pd}", "0", "0", {});
    e.links = "<LINK><TYPE>eConsole</TYPE><CABLE><FROM>p0</FROM><PORT>RS 232</PORT><TO>r</TO><PORT>Console</PORT></CABLE></LINK>"
              "<LINK><TYPE>ePower</TYPE><CABLE><FROM>pd</FROM><PORT>Power0</PORT><TO>r</TO><PORT>Power</PORT></CABLE></LINK>"
              "<LINK><TYPE>eSerial</TYPE><CABLE><FROM>r</FROM><PORT>Serial0/0/1</PORT><TO>r2</TO><PORT>Serial0/0/0</PORT>"
              "<DCEDEV>r</DCEDEV><DCEPORT>Serial0/0/1</DCEPORT></CABLE></LINK>";
    e.nodes = nodeXml("Branch", "{router2}") + nodeXml("PD0", "{pd}");
    const auto geo = [](const QString &a, const QString &b, int link) {
        return QString("<GEOCONNECTIONITEM><StartX>1</StartX><Color>#000000</Color><PhysicalObject1>{city},{office},%1</PhysicalObject1>"
                       "<PhysicalObject2>{city},{office},%2</PhysicalObject2><Link>%3</Link></GEOCONNECTIONITEM>")
            .arg(a, b)
            .arg(link);
    };
    const auto pdu = [](const QString &source, const QString &destination) {
        return QString("<PDU><TYPE patterned=\"no\">0</TYPE><CUSTOM_TYPE></CUSTOM_TYPE><SOURCE>%1</SOURCE><PORT/>"
                       "<DESTINATION device=\"%2\"></DESTINATION><COLOR>-462190</COLOR></PDU>")
            .arg(source, destination);
    };
    e.root = "<SCENARIOSET><SCENARIO><NAME translate=\"true\">Scenario 0</NAME>" + pdu("p0", "r") + pdu("r", "p1") + pdu("p0", "p1")
             + "</SCENARIO></SCENARIOSET><GEOVIEW_GRAPHICSITEMS><ParentPhyObject><Path>{city},{office}</Path><GeoConnectionItems>"
             + geo("{router}", "{switch}", 3) + geo("{pc0}", "{switch}", 4) + geo("{router2}", "{router}", 5)
             + "</GeoConnectionItems></ParentPhyObject></GEOVIEW_GRAPHICSITEMS>";
    return e;
}

// ---- wireless: ENGINE/WIRELESS_SERVER (access point) and WIRELESS_CLIENT (a computer's card) ----
static QString wirelessCommon(const QString &ssid, const QString &auth, const QString &key = {})
{
    const QString encrypt = auth == "0" ? "0" : "4";
    const QString keys = key.isEmpty() ? QString()
                                       : QString("<WEP_PROCESS><KEY>%1</KEY><USERID/><PASSWORD/><ENCRYPTION>%2</ENCRYPTION></WEP_PROCESS>")
                                             .arg(key, encrypt);
    return QString("<WIRELESS_COMMON><NETWORK_MODE>7</NETWORK_MODE><SSID>%1</SSID><ENCRYPT_TYPE>%3</ENCRYPT_TYPE>"
                   "<AUTHEN_TYPE>%2</AUTHEN_TYPE><RADIO_BAND>0</RADIO_BAND><WIDE_CHANNEL>0</WIDE_CHANNEL>"
                   "<STANDARD_CHANNEL>0</STANDARD_CHANNEL>%4<STANDARD_CHANNEL5G>112</STANDARD_CHANNEL5G></WIRELESS_COMMON>")
        .arg(ssid, auth, encrypt, keys);
}
static Extras wirelessDevices(const QString &auth = "4", const QString &key = "secret123")
{
    Extras e;
    const QString profile = QString("<WIRELESS_PROFILE><NAME>Default</NAME><SSID>Lab</SSID><AUTHEN_TYPE>%1</AUTHEN_TYPE>"
                                    "<ENCRYPT_TYPE>%2</ENCRYPT_TYPE><WEP_KEY>%3</WEP_KEY></WIRELESS_PROFILE>")
                                .arg(auth, auth == "0" ? "0" : "4", key);
    const QString radio = slotXml("ePtRepeaterModule", "PT-REPEATER-NM-1CFE", portXml("eCopperFastEthernet"))
                          + "<SLOT><TYPE>eNonRemovableModule</TYPE><MODULE><TYPE>eNonRemovableModule</TYPE><MODEL/><PORT><TYPE>"
                            "eAccessPointWirelessG</TYPE><POWER>true</POWER></PORT></MODULE></SLOT>";
    e.devices = deviceXml("AccessPoint", "AccessPoint-PT", "Radio", "ap", "{ap}", "700", "300",
                          moduleTreeXml(radio) + "<WIRELESS_SERVER>" + wirelessCommon("Lab", auth, key)
                              + "<SSID_BROADCAST_ENABLED>1</SSID_BROADCAST_ENABLED></WIRELESS_SERVER>")
                + deviceXml("Laptop", "Laptop-PT", "Lap", "lp", "{lp}", "720", "300",
                            moduleTreeXml(slotXml("ePtLaptopModule", "PT-LAPTOP-NM-1W", portXml("eHostWirelessG")))
                                + "<WIRELESS_CLIENT>" + wirelessCommon("Lab", auth, key) + "<PROFILES>" + profile
                                + "</PROFILES><CURRENT_PROFILE>" + profile + "</CURRENT_PROFILE></WIRELESS_CLIENT>");
    e.nodes = nodeXml("Radio", "{ap}") + nodeXml("Lap", "{lp}");
    return e;
}
static AccessPoint *accessPointOf(Topology &t)
{
    for (const auto &d : t.devices()) {
        if (d->kind() == DeviceKind::AccessPoint)
            return static_cast<AccessPoint *>(d.get());
    }
    return nullptr;
}
static Pc *laptopOf(Topology &t)
{
    for (const auto &d : t.devices()) {
        if (d->name == "Lap")
            return dynamic_cast<Pc *>(d.get());
    }
    return nullptr;
}
static ptxml::Element *wirelessCommonOf(const PktExport &saved, const QString &ref, QStringView section)
{
    return saved.document->device(ref)->child(u"ENGINE")->child(section)->child(u"WIRELESS_COMMON");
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
    Router *branch = nullptr;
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
            else if (d->name == "Branch")
                branch = dynamic_cast<Router *>(d.get());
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
// The LINEs of a device's RUNNINGCONFIG (or another config element).
static QStringList configLines(const ptxml::Element &root, const QString &ref, QStringView config = u"RUNNINGCONFIG")
{
    QStringList lines;
    for (const auto &device : root.child(u"NETWORK")->child(u"DEVICES")->all(u"DEVICE")) {
        const ptxml::Element *engine = device->child(u"ENGINE");
        if (engine->textOf(u"SAVE_REF_ID") != ref)
            continue;
        for (const ptxml::Element *line : engine->child(config)->all(u"LINE"))
            lines << line->text;
    }
    return lines;
}
static QStringList configLines(const PktExport &saved, const QString &ref, QStringView config = u"RUNNINGCONFIG")
{
    return configLines(*saved.document->root, ref, config);
}
// `lines` with `inserted` placed before the first occurrence of `before`.
static QStringList insertedBefore(QStringList lines, const QString &before, const QStringList &inserted)
{
    const int at = int(lines.indexOf(before));
    for (int i = 0; i < int(inserted.size()); ++i)
        lines.insert(at + i, inserted[i]);
    return lines;
}
static std::unique_ptr<ptxml::Element> configElement(const QStringList &lines)
{
    QString error;
    return ptxml::parse(configXml(lines).toUtf8(), &error);
}
static QStringList lineTexts(const ptxml::Element &config)
{
    QStringList lines;
    for (const ptxml::Element *line : config.all(u"LINE"))
        lines << line->text;
    return lines;
}
// The element names and texts of a LINK's CABLE, in order ("FROM=r").
static QStringList cableFields(const ptxml::Element &link)
{
    QStringList fields;
    for (const auto &child : link.child(u"CABLE")->children)
        fields << child->name + "=" + child->text;
    return fields;
}
static int countAll(const ptxml::Element &root, QStringView name)
{
    int count = root.name == name ? 1 : 0;
    for (const auto &child : root.children)
        count += countAll(*child, name);
    return count;
}
// Every element whose text or an attribute is `value`, or whose text contains `part`.
static QStringList mentions(const ptxml::Element &root, const QString &value, const QString &part)
{
    QStringList found;
    bool hit = root.text.trimmed() == value || (!part.isEmpty() && root.text.contains(part));
    for (const auto &attribute : root.attributes)
        hit = hit || attribute.second == value;
    if (hit)
        found << root.path();
    for (const auto &child : root.children)
        found << mentions(*child, value, part);
    return found;
}
static QStringList vlanNumbers(const ptxml::Element &device)
{
    QStringList numbers;
    for (const ptxml::Element *v : device.child(u"ENGINE")->child(u"VLANS")->all(u"VLAN"))
        numbers << v->attribute(u"number") + ":" + v->attribute(u"name");
    return numbers;
}


// ---- real files (PKT_SAMPLES_DIR, PKT_SAMPLE) ----
static PktImport importAny(const QByteArray &data, Topology &t)
{
    return data.trimmed().startsWith('<') ? importPacketTracerXml(data, t) : importPacketTracerFile(data, t);
}
static bool readAll(const QString &path, QByteArray *data)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    *data = file.readAll();
    return true;
}
// The decoded XML files of a directory that NetSim opens: version 9 and up, root PACKETTRACER5
// (templates and activities have other roots).
static QStringList importableSamples(const QString &dir)
{
    QStringList found;
    for (const QString &name : QDir(dir).entryList({"*.xml"}, QDir::Files, QDir::Name)) {
        QByteArray data;
        if (!readAll(QDir(dir).filePath(name), &data))
            continue;
        const QByteArray head = data.left(4096);
        int root = head.indexOf('<');
        while (root >= 0 && root + 1 < head.size() && (head[root + 1] == '?' || head[root + 1] == '!'))
            root = head.indexOf('<', root + 1);
        if (root < 0 || !head.mid(root).startsWith("<PACKETTRACER5>"))
            continue;
        const int at = head.indexOf("<VERSION>");
        const int major = at < 0 ? 0 : head.mid(at + 9, 4).split('.').value(0).toInt();
        if (major >= 9 && data.contains("<DEVICES>"))
            found << name;
    }
    return found;
}
// A saved copy of an unedited file differs from it in nothing; returns the first differences.
static QStringList idempotenceDiff(const QByteArray &data)
{
    Topology t;
    const PktImport import = importAny(data, t);
    if (!import.result.ok)
        return {"import failed: " + import.result.error};
    t.sim().runUntilIdle();
    const PktExport saved = exportPacketTracer(t, *import.document);
    if (!saved.result.ok)
        return {"export failed: " + saved.result.error};
    QString error;
    const auto written = ptxml::parse(saved.xml, &error);
    if (!written)
        return {"unreadable: " + error};
    return ptxml::diff(*import.document->root, *written);
}
// What roundTripEdits changed, for the checks after the re-import.
struct RoundTripEdits {
    QString renamed, newName, addressed, port, address, removedCable;
    double x = 0, y = 0;
    int devices = 0, links = 0;
};
// Renames and moves the first device, readdresses the first suitable router interface or computer
// and removes one cable; saves, re-imports the saved XML and returns the problems found ("" =
// none). `edits` says what was done.
static QStringList roundTrip(const QByteArray &data, RoundTripEdits *edits)
{
    Topology t;
    const PktImport import = importAny(data, t);
    if (!import.result.ok)
        return {"import failed: " + import.result.error};
    const PktDocument &doc = *import.document;
    const auto inDocument = [&](const Device *d) { return doc.device(doc.deviceRef.value(d->id())) != nullptr; };
    RoundTripEdits e;
    Device *first = nullptr;
    for (const auto &d : t.devices()) {
        if (!first && inDocument(d.get()))
            first = d.get();
    }
    if (!first)
        return {"no device in the file"};
    e.renamed = first->name;
    e.newName = "Büro " + first->name + " (1)";
    first->name = e.newName;
    first->x += 30;
    first->y += 45;
    e.x = first->x;
    e.y = first->y;
    // One address: a router interface, else a computer's.
    for (const auto &d : t.devices()) {
        if (!e.addressed.isEmpty() || !inDocument(d.get()))
            continue;
        if (auto *router = dynamic_cast<Router *>(d.get())) {
            for (const auto &iface : router->interfaces()) {
                if (!iface->isVirtual() && iface->hasAddress && iface->network().prefix() <= 29) {
                    const Ipv4Network net = iface->network();
                    const Ipv4Address last(net.broadcast().value() - 1), firstHost(net.address().value() + 1);
                    const Ipv4Address moved = iface->address == last ? firstHost : last;
                    if (!router->setInterfaceAddress(*iface, moved, net.prefix()).ok)
                        continue;
                    e.addressed = d->name;
                    e.port = iface->name;
                    e.address = moved.toString();
                    break;
                }
            }
        }
    }
    if (e.addressed.isEmpty()) {
        for (const auto &d : t.devices()) {
            auto *pc = dynamic_cast<Pc *>(d.get());
            if (!e.addressed.isEmpty() || !pc || !inDocument(pc) || pc->dhcpEnabled() || !pc->nic().hasAddress)
                continue;
            const Ipv4Network net = pc->nic().network();
            const Ipv4Address last(net.broadcast().value() - 1), firstHost(net.address().value() + 1);
            const Ipv4Address moved = pc->nic().address == last ? firstHost : last;
            if (!pc->setAddress(moved, net.prefix()).ok)
                continue;
            e.addressed = pc->name;
            e.port = pc->nic().name;
            e.address = moved.toString();
        }
    }
    int cable = 0;
    for (const auto &l : t.links()) {
        if (!cable && doc.linkKey.contains(l->id)) {
            cable = l->id;
            e.removedCable = l->a->device->name + " " + l->a->name + " - " + l->b->device->name + " " + l->b->name;
        }
    }
    if (cable)
        t.removeLink(cable);
    t.sim().runUntilIdle();
    e.devices = int(countAll(*doc.root, u"DEVICE"));
    e.links = int(countAll(*doc.root, u"LINK")) - (cable ? 1 : 0);
    const PktExport saved = exportPacketTracer(t, doc);
    if (!saved.result.ok)
        return {"export failed: " + saved.result.error};
    Topology again;
    const PktImport reopened = importPacketTracerXml(saved.xml, again);
    if (!reopened.result.ok)
        return {"re-import failed: " + reopened.result.error};
    QStringList problems;
    if (int(countAll(*saved.document->root, u"DEVICE")) != e.devices)
        problems << "DEVICE count changed";
    if (int(countAll(*saved.document->root, u"LINK")) != e.links)
        problems << "LINK count is not the original's minus the removed cable";
    Device *renamed = nullptr;
    Device *addressed = nullptr;
    for (const auto &d : again.devices()) {
        if (d->name == e.newName)
            renamed = d.get();
        if (d->name == e.addressed)
            addressed = d.get();
    }
    if (!renamed)
        problems << "renamed device \"" + e.newName + "\" is missing";
    else if (qAbs(renamed->x - e.x) > 0.01 || qAbs(renamed->y - e.y) > 0.01)
        problems << QString("moved device is at %1,%2, not %3,%4").arg(renamed->x).arg(renamed->y).arg(e.x).arg(e.y);
    if (!e.addressed.isEmpty()) {
        const Interface *iface = addressed ? addressed->interface(e.port) : nullptr;
        if (!iface || !iface->hasAddress || iface->address.toString() != e.address)
            problems << QString("%1 %2 is not %3 after the save").arg(e.addressed, e.port, e.address);
    }
    if (edits)
        *edits = e;
    return problems;
}

// ---- Packet Tracer round 1 (developer): the files to open in Packet Tracer ----
static QString pkt(double v) { return QString::number(v / kPositionScale, 'f', 2); } // Packet Tracer's coordinates
// Opens `inputPath` and writes the saved copy to `outputPath`; `edit` changes the topology and
// returns the lines describing it. The diff against the original goes to `<output>.diff.txt`.
template <typename Edit>
static QString writeRoundOneFile(const QString &inputPath, const QString &outputPath, Edit edit, QStringList *description)
{
    QByteArray data;
    if (!readAll(inputPath, &data))
        return "cannot read " + inputPath;
    Topology t;
    const PktImport import = importPacketTracerFile(data, t);
    if (!import.result.ok)
        return import.result.error;
    t.sim().runUntilIdle();
    *description = edit(t, *import.document);
    const PktExport saved = exportPacketTracer(t, *import.document);
    if (!saved.result.ok)
        return saved.result.error;
    for (const QString &w : saved.warnings)
        *description << "warning: " + w;
    QFile out(outputPath);
    if (!out.open(QIODevice::WriteOnly) || out.write(encodePktFile(saved.xml)) < 0)
        return "cannot write " + outputPath;
    return {};
}

// ---- networks built in NetSim, saved with the shipped template library ----
static QString libraryFolder() { return QStringLiteral(NETSIM_SOURCE_DIR "/resources/pt-library"); }
static const QString kSwitch3Warning = "Switch3 (IE-9320-26S2C) was left out of the saved file: NetSim has no Packet "
                                       "Tracer 9.0.1 template for this model yet.";

// Copies the shipped library's files into `folder`, all but `left`.
static bool copyLibraryWithout(const QString &folder, const QString &left)
{
    const QDir shipped(libraryFolder());
    for (const QString &name : shipped.entryList({"*.pkt"}, QDir::Files)) {
        if (name != left && !QFile::copy(shipped.filePath(name), QDir(folder).filePath(name)))
            return false;
    }
    return QFile::exists(QDir(folder).filePath("base.pkt")) && !QFile::exists(QDir(folder).filePath(left));
}
static Device *addModel(Topology &t, const QString &model, const QString &name, double x = 150, double y = 150)
{
    const DeviceModel *found = findModel(model);
    Device *dev = found ? t.addDevice(*found, x, y) : nullptr;
    if (dev)
        dev->name = name;
    return dev;
}
// PC "PC-A" (10.0.0.10/24, gateway 10.0.0.1) cabled to a 2911 "R1" serving it on GigabitEthernet0/0.
struct BuiltNetwork {
    Topology t;
    Pc *pc = nullptr;
    Router *router = nullptr;
    BuiltNetwork()
    {
        pc = static_cast<Pc *>(addModel(t, "PC-PT", "PC-A", 150, 300));
        pc->setAddress(ip("10.0.0.10"), 24);
        pc->setGateway(ip("10.0.0.1"));
        router = dynamic_cast<Router *>(addModel(t, "2911", "R1", 450, 150));
        IosSession s(*router);
        for (const char *line : {"enable", "configure terminal", "hostname R1", "interface GigabitEthernet0/0",
                                 "ip address 10.0.0.1 255.255.255.0", "no shutdown", "end"})
            s.execute(line);
        t.connect(pc->nic(), *router->interface("GigabitEthernet0/0"));
    }
};
static Device *deviceNamed(const Topology &t, const QString &name)
{
    for (const auto &dev : t.devices()) {
        if (dev->name == name)
            return dev.get();
    }
    return nullptr;
}
static std::vector<ptxml::Element *> devicesOf(const ptxml::Element &root)
{
    return root.child(u"NETWORK")->child(u"DEVICES")->all(u"DEVICE");
}
static ptxml::Element *deviceNamed(const ptxml::Element &root, const QString &name)
{
    for (ptxml::Element *device : devicesOf(root)) {
        if (device->child(u"ENGINE")->textOf(u"NAME") == name)
            return device;
    }
    return nullptr;
}
// The NODE a DEVICE's WORKSPACE/PHYSICAL ends in.
static ptxml::Element *physicalNode(const ptxml::Element &root, const ptxml::Element &device)
{
    return nodeNamed(root, device.child(u"WORKSPACE")->textOf(u"PHYSICAL").section(',', -1).trimmed());
}
// A device's port names as NetSim has them, sorted.
static QStringList portNamesOf(const Device &dev)
{
    QStringList names;
    for (const auto &iface : dev.interfaces()) {
        if (!iface->internal && !iface->isVirtual())
            names << iface->name;
    }
    names.sort();
    return names;
}
static QStringList consistencyOf(const PktExport &saved)
{
    return saved.document ? ptConsistencyProblems(*saved.document->root) : QStringList{"no document"};
}
// The fixture with an HWIC-4ESW (which NetSim does not simulate) in the 1841's slot 0/1, its
// FastEthernet0/1/0 cabled to the switch.
static QByteArray cabledHwic4esw()
{
    const QString port = portXml("eCopperFastEthernet");
    Extras cabled;
    cabled.links = linkXml("s", "FastEthernet0/4", "r", "FastEthernet0/1/0");
    return fixture(plainRouter(), cabled)
        .replace(tree1841().toUtf8(), tree1841(slotXml("eInterfaceCard", "HWIC-4ESW", port + port + port + port)).toUtf8());
}
// The LINKs below `root` whose cable names the port `port`.
static int cablesNaming(const ptxml::Element &root, const QString &port)
{
    int count = 0;
    for (const ptxml::Element *link : root.child(u"NETWORK")->child(u"LINKS")->all(u"LINK")) {
        for (const ptxml::Element *name : link->child(u"CABLE")->all(u"PORT"))
            count += name->text == port ? 1 : 0;
    }
    return count;
}
// The elements named `name` below `e`, depth first.
static void allNamed(ptxml::Element &e, QStringView name, std::vector<ptxml::Element *> &found)
{
    for (const auto &child : e.children) {
        if (child->name == name)
            found.push_back(child.get());
        allNamed(*child, name, found);
    }
}
// The device-level settings naming a port, "DHCP_CLIENT=FastEthernet0", in document order.
static QStringList hostPortSettings(ptxml::Element &device)
{
    QStringList out;
    ptxml::Element *engine = device.child(u"ENGINE");
    for (const auto &[top, entry, leaf] :
         {std::tuple{"DHCP_CLIENT", "PORT_DATA_ENTRY", "PORT"}, std::tuple{"DHCPV6_MAIN", "PORT", "PORT_NAME"},
          std::tuple{"DHCP_SERVERS", "ASSOCIATED_PORT", "NAME"}, std::tuple{"NDV6", "PORT_DATA_PAIR", "PORT_NAME"}}) {
        ptxml::Element *section = engine->child(QString::fromLatin1(top));
        std::vector<ptxml::Element *> entries;
        if (section)
            allNamed(*section, QString::fromLatin1(entry), entries);
        for (const ptxml::Element *e : entries)
            out << QString::fromLatin1(top) + "=" + e->textOf(QString::fromLatin1(leaf));
    }
    return out;
}
// The card ports (slot `slot`) of a device in a document.
static std::vector<PtPortRef> slotPorts(ptxml::Element &device, int slot)
{
    std::vector<PtPortRef> out;
    for (const PtPortRef &ref : ptPortNames(*device.child(u"ENGINE")))
        if (ref.slotIndex == slot)
            out.push_back(ref);
    return out;
}
static bool isSerial(const PtPortRef &ref) { return ref.ptType == u"eSerial" || ref.ptType == u"eSmartSerial"; }
// Every MACADDRESS in a document.
static QSet<QString> macsOf(ptxml::Element &root)
{
    std::vector<ptxml::Element *> macs;
    allNamed(root, u"MACADDRESS", macs);
    QSet<QString> out;
    for (const ptxml::Element *mac : macs)
        if (!mac->text.trimmed().isEmpty())
            out.insert(mac->text.trimmed());
    return out;
}
// A realistic opened document: BuiltNetwork saved from scratch and opened again, so it has Packet
// Tracer's location tree. `edit` changes the saved XML before it is opened.
struct Reopened {
    Topology t;
    PktImport import;
    std::unique_ptr<ptxml::Element> original;
    explicit Reopened(PtTemplateLibrary &library, const std::function<void(ptxml::Element &)> &edit = {})
    {
        BuiltNetwork n;
        PtIds ids(7);
        const PktExport scratch = exportPacketTracerFromScratch(n.t, 0, &library, &ids);
        QString error;
        std::unique_ptr<ptxml::Element> root = ptxml::parse(scratch.xml, &error);
        if (!root)
            return;
        if (edit)
            edit(*root);
        const QByteArray xml = ptxml::write(*root);
        import = importPacketTracerXml(xml, t);
        original = ptxml::parse(xml, &error);
    }
};
// The SAVE_REF_ID and NODE uuid of a device in a document.
static QString refOf(const ptxml::Element &device) { return device.child(u"ENGINE")->textOf(u"SAVE_REF_ID"); }
static QString uuidOf(const ptxml::Element &device)
{
    return device.child(u"WORKSPACE")->textOf(u"PHYSICAL").section(',', -1).trimmed();
}
static QString devAddrOf(const ptxml::Element &device)
{
    return device.child(u"WORKSPACE")->child(u"LOGICAL")->textOf(u"DEV_ADDR");
}
// "PC-A FastEthernet0 - S1 FastEthernet0/1 (straight)" for every cable, sorted.
static QStringList cablesOf(const Topology &t)
{
    QStringList cables;
    for (const auto &link : t.links())
        cables << QString("%1 %2 - %3 %4 (%5)")
                      .arg(link->a->device->name, link->a->name, link->b->device->name, link->b->name, cableTypeName(link->type));
    cables.sort();
    return cables;
}

// ---- the Packet Tracer stops' lab edits (round 3, stop 5) ----
// Runs `lines` in IOS configuration mode; returns the errors IOS printed.
static QString iosErrors(Device &device, const QStringList &lines)
{
    IosSession s(device);
    QString text;
    s.onOutput = [&](const QString &t) { text += t; };
    for (const QString &line : QStringList{"enable", "configure terminal"} + lines + QStringList{"end"})
        s.execute(line);
    // IOS reports errors as "% ..." or "%Error ..."; "%LINK-5-CHANGED" and the like are news.
    QStringList errors;
    for (const QString &line : text.split('\n')) {
        if (line.startsWith("% ") || line.startsWith("%Error"))
            errors << line;
    }
    return errors.join('\n');
}
// What round 3 checks in Greifswald_Rostock_Putbus.pkt (rounds 1 and 2 did not): hostname, umlaut
// name, description, interface state, clock rate, routes, DHCP relay, a new serial cable.
struct GreifswaldEdits {
    QStringList description; // one line per edit, for the README
    QStringList esw;         // the HWIC-4ESW ports (NetSim does not simulate the card), left alone
    QList<Router *> routers;
    Router *hub = nullptr; // the router edited
    QString oldName;
    Interface *lan = nullptr, *dce = nullptr;
    bool newCable = false;
};
static void editGreifswald(Topology &t, const PktDocument &doc, GreifswaldEdits *e)
{
    const auto inDocument = [&](const Device *x) { return doc.device(doc.deviceRef.value(x->id())) != nullptr; };
    for (const auto &x : t.devices()) {
        auto *router = dynamic_cast<Router *>(x.get());
        if (router && x->kind() == DeviceKind::Router && inDocument(router))
            e->routers << router;
    }
    QVERIFY(!e->routers.isEmpty());
    const auto serials = [](const Device &d, bool cabled) {
        QList<Interface *> found;
        for (const auto &p : d.interfaces()) {
            if (p->media == PortMedia::Serial && !p->isVirtual() && bool(p->link) == cabled)
                found << p.get();
        }
        return found;
    };
    // The router with the most serial cables is the one edited.
    Router *hub = e->routers.first();
    for (Router *r : e->routers) {
        if (serials(*r, true).size() > serials(*hub, true).size())
            hub = r;
    }
    e->hub = hub;
    // Its ports of a module NetSim does not simulate (HWIC-4ESW) stay exactly as they are.
    for (Router *r : e->routers) {
        for (const auto &p : r->interfaces()) {
            if (p->media == PortMedia::Other && p->slot >= 0)
                e->esw << QString("%1 %2 (%3, %4)").arg(r->name, p->name, r->unsimulatedModule(p->slot), p->link ? "cabled" : "no cable");
        }
    }
    QStringList &d = e->description;
    e->oldName = hub->name;
    const QString oldHostname = hub->hostname;
    hub->name = "Rügen-R1";
    QCOMPARE(iosErrors(*hub, {"hostname Ruegen-R1"}), QString());
    d << QString("Router \"%1\" (%2): display name \"%1\" -> \"Rügen-R1\"; IOS hostname \"%3\" -> \"Ruegen-R1\" (hostname line and "
                 "SYS_NAME; NetSim's hostname command, like IOS, takes no umlaut)")
             .arg(e->oldName, hub->model().id, oldHostname);
    // An address, a description and "no shutdown" on its first cabled Ethernet port.
    Interface *lan = nullptr;
    for (const auto &p : hub->interfaces()) {
        if (!lan && p->media == PortMedia::Copper && !p->isVirtual() && p->link && p->slot < 0)
            lan = p.get();
    }
    QVERIFY(lan);
    e->lan = lan;
    const Ipv4Network lanNet(Ipv4Address::parse("10.31.0.0").value(), 24);
    for (const auto &x : t.devices()) {
        for (const auto &p : x->interfaces())
            QVERIFY2(!(p->hasAddress && p->network().contains(lanNet.address())), "10.31.0.0/24 is in use in the file");
    }
    const QString lanBefore = QString("%1, %2").arg(lan->hasAddress ? lan->address.toString() + "/" + QString::number(lan->prefix) : "no address",
                                                   lan->adminUp ? "enabled" : "shut down");
    QCOMPARE(iosErrors(*hub, {"interface " + lan->name, "ip address 10.31.0.1 255.255.255.0", "description LAN Rügen", "no shutdown",
                              "ip helper-address 10.31.0.250"}),
             QString());
    QVERIFY(lan->hasAddress && lan->adminUp && lan->description == "LAN Rügen" && lan->hasHelper);
    d << QString("  %1 (to %2 %3): %4 -> ip address 10.31.0.1 255.255.255.0, enabled (no shutdown), description \"LAN Rügen\", "
                 "ip helper-address 10.31.0.250")
             .arg(lan->name, lan->peer()->device->name, lan->peer()->name, lanBefore);
    // A serial port where this router is the DCE end of its cable: clock rate 64000.
    Interface *dce = nullptr;
    for (Interface *p : serials(*hub, true)) {
        const ptxml::Element *link = doc.link(doc.linkKey.value(p->link->id));
        const ptxml::Element *cable = link ? link->child(u"CABLE") : nullptr;
        if (!dce && cable && cable->textOf(u"DCEDEV") == doc.deviceRef.value(hub->id()) && cable->textOf(u"DCEPORT") == p->name)
            dce = p;
    }
    QVERIFY2(dce, "no serial DCE end on the edited router");
    e->dce = dce;
    const quint32 oldRate = dce->clockRate;
    QCOMPARE(iosErrors(*hub, {"interface " + dce->name, "clock rate 64000"}), QString());
    QCOMPARE(dce->clockRate, quint32(64000));
    d << QString("  %1 (DCE end of the serial cable to %2 %3): clock rate %4 -> 64000")
             .arg(dce->name, dce->peer()->device->name, dce->peer()->name, oldRate ? QString::number(oldRate) : "none");
    // Routes: one added and one exact-form route removed, or two added when it has none.
    const std::vector<Route> routes = hub->staticRoutes();
    if (!routes.empty()) {
        const Route gone = routes.front();
        QCOMPARE(iosErrors(*hub, {QString("no ip route %1 %2 %3").arg(gone.network.address().toString(), gone.network.mask().toString(),
                                                                       gone.nextHop.toString()),
                                  "ip route 10.32.0.0 255.255.255.0 10.31.0.2"}),
                 QString());
        d << QString("  ip route %1 %2 %3 removed; ip route 10.32.0.0 255.255.255.0 10.31.0.2 added")
                 .arg(gone.network.address().toString(), gone.network.mask().toString(), gone.nextHop.toString());
    } else {
        QCOMPARE(iosErrors(*hub, {"ip route 10.32.0.0 255.255.255.0 10.31.0.2", "ip route 10.33.0.0 255.255.255.0 10.31.0.3"}), QString());
        QCOMPARE(hub->staticRoutes().size(), size_t(2));
        d << "  the router had no static route to remove: two added, ip route 10.32.0.0 255.255.255.0 10.31.0.2 and "
             "ip route 10.33.0.0 255.255.255.0 10.31.0.3";
    }
    // An unused interface shut down, where there is an enabled one.
    Interface *unused = nullptr;
    for (Router *r : e->routers) {
        for (const auto &p : r->interfaces()) {
            if (!unused && !p->link && p->adminUp && !p->isVirtual() && p->media != PortMedia::Other && p.get() != lan && p.get() != dce)
                unused = p.get();
        }
    }
    if (unused) {
        QCOMPARE(iosErrors(*unused->device, {"interface " + unused->name, "shutdown"}), QString());
        d << QString("Router \"%1\": unused %2 enabled -> shut down").arg(unused->device->name, unused->name);
    } else {
        d << "Shutting down an unused interface: not possible here, every unused router interface in the file is already shut "
             "down (the \"no shutdown\" direction is covered by the LAN port above)";
    }
    // A serial cable between two other routers' free serial ports.
    Interface *serialA = nullptr, *serialB = nullptr;
    for (Router *r : e->routers) {
        const QList<Interface *> free = serials(*r, false);
        if (free.isEmpty() || (serialA && serialA->device == r))
            continue;
        if (!serialA)
            serialA = free.first();
        else if (!serialB)
            serialB = free.first();
    }
    if (serialA && serialB) {
        const Result cabled = t.connect(*serialA, *serialB, CableType::Serial);
        QVERIFY2(cabled.ok, qPrintable(cabled.error));
        e->newCable = true;
        d << QString("New serial cable: %1 %2 (DCE end) - %3 %4 (a new LINK with DCEDEV/DCEPORT naming %1 %2)")
                 .arg(serialA->device->name, serialA->name, serialB->device->name, serialB->name);
    } else {
        d << "New serial cable: not possible, no two routers have a free serial port";
    }
    t.sim().runUntilIdle();
}
// The Greifswald edits read back from the saved file: the edits there, the module NetSim does not
// simulate and its ports untouched, every other device and cable still there.
static void checkGreifswaldEdits(const GreifswaldEdits &e, const PktDocument &doc, const PktExport &saved)
{
    Topology again;
    const PktImport reread = importPacketTracerXml(saved.xml, again);
    QVERIFY2(reread.result.ok, qPrintable(reread.result.error));
    Router *back = nullptr;
    for (const auto &x : again.devices()) {
        if (x->name == "Rügen-R1")
            back = dynamic_cast<Router *>(x.get());
    }
    QVERIFY(back);
    QCOMPARE(back->hostname, QString("Ruegen-R1"));
    QCOMPARE(back->interface(e.lan->name)->address, ip("10.31.0.1"));
    QCOMPARE(back->interface(e.lan->name)->description, QString("LAN Rügen"));
    QVERIFY(back->interface(e.lan->name)->hasHelper);
    QCOMPARE(back->interface(e.dce->name)->clockRate, quint32(64000));
    QCOMPARE(back->staticRoutes().size(), e.hub->staticRoutes().size());
    QStringList eswAgain;
    for (const auto &x : again.devices()) {
        for (const auto &p : x->interfaces()) {
            if (x->kind() == DeviceKind::Router && p->media == PortMedia::Other && p->slot >= 0)
                eswAgain << QString("%1 %2 (%3, %4)").arg(x->name == "Rügen-R1" ? e.oldName : x->name, p->name,
                                                          x->unsimulatedModule(p->slot), p->link ? "cabled" : "no cable");
        }
    }
    QCOMPARE(eswAgain, e.esw);
    for (const Router *r : e.routers) {
        const QString ref = doc.deviceRef.value(r->id());
        QStringList before = configLines(*doc.root, ref), after = configLines(*saved.document->root, ref);
        const auto eswBlocks = [](const QStringList &lines) {
            QStringList found;
            bool in = false;
            for (const QString &line : lines) {
                if (!line.startsWith(' '))
                    in = line.startsWith("interface FastEthernet0/1/");
                if (in)
                    found << line;
            }
            return found;
        };
        QCOMPARE(eswBlocks(after), eswBlocks(before));
    }
    QCOMPARE(countAll(*saved.document->root, u"DEVICE"), countAll(*doc.root, u"DEVICE"));
    QCOMPARE(countAll(*saved.document->root, u"LINK"), countAll(*doc.root, u"LINK") + (e.newCable ? 1 : 0));
}
// AB11 Routing.pkt saved twice: its first computer with a static address and a gateway set to DHCP,
// then that save opened again and the computer set back to its address.
struct Ab11DhcpToStatic {
    QString pcName;
    Ipv4Address address, gateway;
    int prefix = 0;
    QByteArray original, step, last; // the decoded file, the first save (DHCP), the second (static again)
};
static void ab11DhcpToStatic(const QByteArray &ab11File, Ab11DhcpToStatic *out)
{
    Topology first;
    const PktImport opened = importPacketTracerFile(ab11File, first);
    QVERIFY2(opened.result.ok, qPrintable(opened.result.error));
    first.sim().runUntilIdle();
    Pc *pc = nullptr;
    for (const auto &x : first.devices()) {
        auto *candidate = dynamic_cast<Pc *>(x.get());
        if (!pc && candidate && !candidate->dhcpEnabled() && candidate->nic().hasAddress && candidate->hasGateway
            && opened.document->device(opened.document->deviceRef.value(candidate->id())))
            pc = candidate;
    }
    QVERIFY2(pc, "no computer with a static address in AB11");
    out->pcName = pc->name;
    out->address = pc->nic().address;
    out->gateway = pc->gateway;
    out->prefix = pc->nic().prefix;
    pc->setDhcpEnabled(true);
    first.sim().runUntilIdle();
    const PktExport step = exportPacketTracer(first, *opened.document);
    QVERIFY2(step.result.ok, qPrintable(step.result.error));
    QCOMPARE(step.warnings, QStringList());
    const ptxml::Element *stepPort = pcPort(step, opened.document->deviceRef.value(pc->id()));
    QCOMPARE(stepPort->textOf(u"UP_METHOD"), QString("1"));
    // The first save opened again, the computer set back to its address.
    Topology second;
    const PktImport reopened = importPacketTracerXml(step.xml, second);
    QVERIFY2(reopened.result.ok, qPrintable(reopened.result.error));
    Pc *same = nullptr;
    for (const auto &x : second.devices()) {
        if (x->name == out->pcName)
            same = dynamic_cast<Pc *>(x.get());
    }
    QVERIFY(same && same->dhcpEnabled());
    same->setDhcpEnabled(false);
    QVERIFY(same->setAddress(out->address, out->prefix).ok);
    QVERIFY(same->setGateway(out->gateway).ok);
    second.sim().runUntilIdle();
    const PktExport last = exportPacketTracer(second, *reopened.document);
    QVERIFY2(last.result.ok, qPrintable(last.result.error));
    QCOMPARE(last.warnings, QStringList());
    const ptxml::Element *finalPort = pcPort(last, reopened.document->deviceRef.value(same->id()));
    QCOMPARE(finalPort->textOf(u"UP_METHOD"), QString("5"));
    QCOMPARE(finalPort->textOf(u"PORT_DHCP_ENABLE"), QString("false"));
    QVERIFY(decodePktFile(ab11File, &out->original).ok);
    out->step = step.xml;
    out->last = last.xml;
}
// Writes `xml` as a Packet Tracer file at `path`, opens it again and returns its consistency
// problems; an unedited save of the reopened file must leave it as it is.
static void writeAndReopen(const QString &path, const QByteArray &xml, PtTemplateLibrary &library, QStringList *problems)
{
    // A new file in place of the old one: overwriting a file just written to a synced folder (the
    // user's Desktop) can time out.
    QSaveFile file(path);
    QVERIFY2(file.open(QIODevice::WriteOnly), qPrintable(path + ": " + file.errorString()));
    QVERIFY2(file.write(encodePktFile(xml)) > 0 && file.commit(), qPrintable(path + ": " + file.errorString()));
    QByteArray written;
    QVERIFY(readAll(path, &written));
    Topology reopened;
    const PktImport again = importPacketTracerFile(written, reopened);
    QVERIFY2(again.result.ok, qPrintable(again.result.error));
    reopened.sim().runUntilIdle();
    *problems = ptConsistencyProblems(*again.document->root);
    const PktExport resaved = exportPacketTracer(reopened, *again.document, 0, &library);
    QVERIFY2(resaved.result.ok, qPrintable(resaved.result.error));
    QString error;
    QCOMPARE(ptxml::diffPktFiles(written, resaved.xml, &error), QString());
    QVERIFY2(error.isEmpty(), qPrintable(error));
}

class TestPktExport : public QObject {
    Q_OBJECT
    PtTemplateLibrary m_library{{libraryFolder()}}; // the shipped one, loaded once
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
    void wirelessImportsIntoOwnedState()
    {
        Opened o(fixture(plainRouter(), wirelessDevices()));
        QVERIFY2(o.import.result.ok, qPrintable(o.import.result.error));
        QCOMPARE(o.import.warnings, QStringList());
        AccessPoint *ap = accessPointOf(o.t);
        Pc *lap = laptopOf(o.t);
        QVERIFY(ap && lap);
        QCOMPARE(ap->ssid, QString("Lab"));
        QCOMPARE(ap->wirelessKey, QString("secret123"));
        QCOMPARE(lap->nic().ssid, QString("Lab"));
        QCOMPARE(lap->nic().wirelessKey, QString("secret123"));
        QVERIFY(!lap->dhcpEnabled()); // the file's static port, not a fresh wireless card's DHCP
        const OwnedState owned = o.import.document->snapshot.value(ap->id());
        QCOMPARE(owned.ssid, QString("Lab"));
        QCOMPARE(owned.wirelessKey, QString("secret123"));
        QCOMPARE(owned.wirelessAuth, QString("4"));
        QCOMPARE(o.import.document->snapshot.value(lap->id()).ssid, QString("Lab"));
        PktExport saved;
        QCOMPARE(o.save(&saved), QStringList()); // no edit: identical
        QCOMPARE(saved.warnings, QStringList());
    }
    // A file's wireless card keeps the network name the file holds, even none, not a fresh card's "Default".
    void openedCardKeepsTheFilesSsid()
    {
        Extras e = wirelessDevices("0", "");
        const int laptop = int(e.devices.indexOf("Laptop-PT"));
        e.devices = e.devices.left(laptop) + e.devices.mid(laptop).replace("<SSID>Lab</SSID>", "<SSID></SSID>");
        Opened o(fixture(plainRouter(), e));
        QVERIFY2(o.import.result.ok, qPrintable(o.import.result.error));
        Pc *lap = laptopOf(o.t);
        QVERIFY(lap);
        QCOMPARE(lap->nic().ssid, QString());
        QCOMPARE(accessPointOf(o.t)->ssid, QString("Lab"));
        PktExport saved;
        QCOMPARE(o.save(&saved), QStringList()); // no edit: identical
    }
    void changingTheAccessPointSsidWritesOnlyTheSsid()
    {
        Opened o(fixture(plainRouter(), wirelessDevices()));
        accessPointOf(o.t)->setWireless("Office", "secret123");
        PktExport saved;
        const QStringList diff = o.save(&saved);
        QCOMPARE(diff.size(), 1);
        QVERIFY2(diff[0].contains("WIRELESS_SERVER/WIRELESS_COMMON/SSID"), qPrintable(diff[0]));
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(wirelessCommonOf(saved, "ap", u"WIRELESS_SERVER")->textOf(u"SSID"), QString("Office"));
        // Saving what was saved changes nothing more.
        PktExport again = exportPacketTracer(o.t, *saved.document);
        QCOMPARE(ptxml::diff(*saved.document->root, *again.document->root), QStringList());
    }
    void changingTheKeyWritesTheKeyAndTheLaptopProfile()
    {
        Opened o(fixture(plainRouter(), wirelessDevices()));
        laptopOf(o.t)->nic().ssid = "Office";
        laptopOf(o.t)->nic().wirelessKey = "newpass456";
        PktExport saved;
        const QStringList diff = o.save(&saved);
        QCOMPARE(saved.warnings, QStringList());
        const ptxml::Element *common = wirelessCommonOf(saved, "lp", u"WIRELESS_CLIENT");
        QCOMPARE(common->textOf(u"SSID"), QString("Office"));
        QCOMPARE(common->child(u"WEP_PROCESS")->textOf(u"KEY"), QString("newpass456"));
        const ptxml::Element *profile = deviceElement(saved, "lp")->child(u"ENGINE")->child(u"WIRELESS_CLIENT")
                                            ->child(u"CURRENT_PROFILE")->child(u"WIRELESS_PROFILE");
        QCOMPARE(profile->textOf(u"SSID"), QString("Office"));
        QCOMPARE(profile->textOf(u"WEP_KEY"), QString("newpass456"));
        QCOMPARE(profile->textOf(u"AUTHEN_TYPE"), QString("4"));
        QCOMPARE(diff.size(), 4); // SSID, KEY (common); SSID, WEP_KEY (current profile)
    }
    void openingAndSecuringANetwork()
    {
        Opened o(fixture(plainRouter(), wirelessDevices("0", "")));
        QCOMPARE(accessPointOf(o.t)->wirelessKey, QString());
        accessPointOf(o.t)->setWireless("Lab", "secret123");
        PktExport saved;
        o.save(&saved);
        QCOMPARE(saved.warnings, QStringList());
        const ptxml::Element *common = wirelessCommonOf(saved, "ap", u"WIRELESS_SERVER");
        QCOMPARE(common->textOf(u"AUTHEN_TYPE"), QString("4"));
        QCOMPARE(common->textOf(u"ENCRYPT_TYPE"), QString("4"));
        QCOMPARE(common->child(u"WEP_PROCESS")->textOf(u"KEY"), QString("secret123"));
        QCOMPARE(common->child(u"WEP_PROCESS")->textOf(u"ENCRYPTION"), QString("4"));
        // The key goes between the channel and the 5 GHz channel, where Packet Tracer keeps it.
        QCOMPARE(common->children[common->indexOf(common->child(u"WEP_PROCESS")) + 1]->name, QString("STANDARD_CHANNEL5G"));
        // And back to open.
        accessPointOf(o.t)->setWireless("Lab", "");
        PktExport reopened = exportPacketTracer(o.t, *saved.document);
        const ptxml::Element *open = wirelessCommonOf(reopened, "ap", u"WIRELESS_SERVER");
        QCOMPARE(open->textOf(u"AUTHEN_TYPE"), QString("0"));
        QCOMPARE(open->textOf(u"ENCRYPT_TYPE"), QString("0"));
        QCOMPARE(open->child(u"WEP_PROCESS")->textOf(u"KEY"), QString());
    }
    void unsupportedSecurityIsNeverWritten()
    {
        Opened o(fixture(plainRouter(), wirelessDevices("1", "1234567890"))); // WEP
        QVERIFY(!o.import.warnings.isEmpty());
        AccessPoint *ap = accessPointOf(o.t);
        QCOMPARE(ap->ssid, QString("Lab"));
        QCOMPARE(ap->wirelessKey, QString());
        PktExport saved;
        QCOMPARE(o.save(&saved), QStringList()); // no edit: identical
        ap->setWireless("Office", "newpass456");
        const QStringList diff = o.save(&saved);
        QCOMPARE(diff.size(), 1); // only the SSID
        QVERIFY(diff[0].contains("/SSID"));
        const ptxml::Element *common = wirelessCommonOf(saved, "ap", u"WIRELESS_SERVER");
        QCOMPARE(common->textOf(u"AUTHEN_TYPE"), QString("1"));
        QCOMPARE(common->child(u"WEP_PROCESS")->textOf(u"KEY"), QString("1234567890"));
        QVERIFY(!saved.warnings.isEmpty());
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
        PktExport saved;
        QCOMPARE(o.save(&saved), QStringList());
        const QStringList expected = {"PC1 is inside a Packet Tracer cluster; its new position is not saved"};
        QCOMPARE(saved.warnings, expected);
        QCOMPARE(exportPacketTracer(o.t, *saved.document).warnings, expected); // and again on the next save
        o.pc1->x -= 30;
        QCOMPARE(exportPacketTracer(o.t, *saved.document).warnings, QStringList());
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
        const QStringList diff = o.save(&saved);
        QCOMPARE(diff.filter("/RUNNINGCONFIG").size(), diff.size() - 6); // 6 PORT fields, the rest config lines
        // The address takes the place of "no ip address"; "shutdown" goes.
        QStringList expected = plainRouter();
        const int block = int(expected.indexOf("interface Serial0/0/0"));
        expected[block + 1] = " ip address 10.1.1.1 255.255.255.252";
        expected[block + 2] = " clock rate 64000";
        expected.insert(block + 1, " description to ISP");
        QCOMPARE(configLines(saved, "r"), expected);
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
        // Packet Tracer's own form of a DHCP computer (verified in a 9.0.1 re-save): the address
        // fields empty, UP_METHOD 1. ENGINE/GATEWAY is the lease's business.
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 5);
        const ptxml::Element *port = pcPort(saved, "p0");
        QCOMPARE(port->textOf(u"PORT_DHCP_ENABLE"), QString("true"));
        QCOMPARE(port->textOf(u"IP"), QString());
        QCOMPARE(port->textOf(u"SUBNET"), QString());
        QCOMPARE(port->textOf(u"PORT_GATEWAY"), QString());
        QCOMPARE(port->textOf(u"UP_METHOD"), QString("1"));
        QCOMPARE(deviceElement(saved, "p0")->child(u"ENGINE")->textOf(u"GATEWAY"), QString("10.0.0.1"));
        QVERIFY(!saved.xml.contains("10.0.0.10"));
        QCOMPARE(saved.warnings, QStringList());
    }
    void writesHostnameToSysName()
    {
        Opened o;
        IosSession s(*o.router);
        for (const char *line : {"enable", "configure terminal", "hostname R1", "end"})
            s.execute(line);
        QCOMPARE(o.router->hostname, QString("R1"));
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 2); // SYS_NAME and the hostname line, where it was
        QCOMPARE(deviceElement(saved, "r")->child(u"ENGINE")->textOf(u"SYS_NAME"), QString("R1"));
        QCOMPARE(deviceElement(saved, "r")->child(u"ENGINE")->textOf(u"NAME"), QString("Gateway"));
        QStringList expected = plainRouter();
        expected.replace(expected.indexOf("hostname Router"), "hostname R1");
        QCOMPARE(configLines(saved, "r"), expected);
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
        QCOMPARE(o.save(&saved).size(), 6);
        const ptxml::Element *port = pcPort(saved, "p2");
        QCOMPARE(port->textOf(u"PORT_DHCP_ENABLE"), QString("false"));
        QCOMPARE(port->textOf(u"UP_METHOD"), QString("5")); // Packet Tracer's static configuration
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
        QCOMPARE(o.save(&saved).size(), 5); // DHCP flag, UP_METHOD, IP, PORT_GATEWAY, GATEWAY (the mask is the same)
        QCOMPARE(pcPort(saved, "p2")->textOf(u"UP_METHOD"), QString("5"));
        QCOMPARE(pcPort(saved, "p2")->textOf(u"IP"), QString("10.0.0.7"));
        QCOMPARE(pcPort(saved, "p2")->textOf(u"SUBNET"), QString("255.255.255.0"));
    }
    // An edit the file has no place for is reported on every save, not only the first.
    void unsavedChangesAreReportedAgain()
    {
        Opened o;
        o.sw->interface("FastEthernet0/1")->description = "uplink"; // the 2950 has no module tree: no PORT to name
        PktExport saved;
        const QStringList diff = o.save(&saved);
        QCOMPARE(diff.size(), 1); // only the running configuration's description line
        QVERIFY(diff[0].contains("RUNNINGCONFIG"));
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
    // ---- running-config merge ----
    void configKeyIgnoresSpelling()
    {
        QCOMPARE(configKey(" encapsulation  dot1q 10 "), configKey("encapsulation dot1Q 10"));
        QCOMPARE(configKey("ip route 0.0.0.0 0.0.0.0 15.0.0.2 "), configKey("ip route 0.0.0.0 0.0.0.0 15.0.0.2"));
        QCOMPARE(configKey(" switchport trunk allowed vlan 10,11,12,20"), configKey(" switchport trunk allowed vlan 10-12,20"));
        QCOMPARE(configKey("ip dhcp excluded-address 10.0.0.1 10.0.0.1"), configKey("ip dhcp excluded-address 10.0.0.1"));
        QVERIFY(configKey("ip route 10.0.0.0 255.0.0.0 1.1.1.1") != configKey("ip route 10.0.0.0 255.0.0.0 1.1.1.2"));
    }
    void noEditKeepsRunningConfigBytes()
    {
        Opened o(fixture(natRouter()));
        QVERIFY(o.router);
        o.t.sim().runUntilIdle();
        PktExport saved;
        QCOMPARE(o.save(&saved), QStringList());
        QCOMPARE(saved.warnings, QStringList());
        const auto engine = [](const ptxml::Element &root) {
            return root.child(u"NETWORK")->child(u"DEVICES")->child(u"DEVICE")->child(u"ENGINE");
        };
        for (QStringView config : {u"RUNNINGCONFIG", u"STARTUPCONFIG"})
            QCOMPARE(ptxml::write(*engine(*saved.document->root)->child(config)), ptxml::write(*engine(*o.original)->child(config)));
    }
    // " no shutdown" and "no ip routing" are read, so they are owned too: an edit replaces them
    // where they are instead of leaving them next to their opposite.
    void noShutdownAndNoIpRoutingAreOwned()
    {
        QStringList router = plainRouter();
        router.insert(router.indexOf(" duplex auto") + 1, " no shutdown"); // FastEthernet0/0
        const QStringList core = {"hostname Core", "!", "no ip routing", "!", "interface FastEthernet0/1", " no shutdown", "!",
                                  "interface Vlan1", " no ip address", " shutdown", "!", "end"};
        Extras e;
        e.devices = deviceXml("MultiLayerSwitch", "3560-24PS", "Core", "m", "{core}", "400", "100",
                              "<SYS_NAME>Core</SYS_NAME>" + configXml(core) + vlansXml());
        Opened o(fixture(router, e));
        QVERIFY(o.router);
        MultilayerSwitch *ml = nullptr;
        for (const auto &d : o.t.devices()) {
            if (d->name == "Core")
                ml = dynamic_cast<MultilayerSwitch *>(d.get());
        }
        QVERIFY(ml && ml->isLayer3() && !ml->ipRouting);
        const auto block = [](const OwnedState &state, const QString &header) {
            for (const ConfigBlock &b : state.config) {
                if (b.header == header)
                    return b.lines;
            }
            return QStringList();
        };
        QVERIFY(block(o.import.document->snapshot.value(o.router->id()), "interface FastEthernet0/0").contains(" no shutdown"));
        QVERIFY(!block(o.import.document->snapshot.value(o.router->id()), "interface FastEthernet0/1").contains(" no shutdown"));
        QVERIFY(block(o.import.document->snapshot.value(ml->id()), "").contains("no ip routing"));
        QVERIFY(block(o.import.document->snapshot.value(ml->id()), "interface FastEthernet0/1").contains(" no shutdown"));
        QCOMPARE(o.save(), QStringList());
        QVERIFY(!runningConfigText(*o.router).contains(" no shutdown")); // IOS never shows it

        o.router->setAdminUp(*o.router->interface("FastEthernet0/0"), false);
        QVERIFY(ml->setIpRouting(true).ok);
        PktExport saved;
        o.save(&saved);
        QStringList shut = router;
        shut.replace(shut.indexOf(" no shutdown"), " shutdown");
        QCOMPARE(configLines(saved, "r"), shut);
        QStringList routing = core;
        routing.replace(routing.indexOf("no ip routing"), "ip routing");
        QCOMPARE(configLines(saved, "m"), routing);
        QCOMPARE(saved.warnings, QStringList());

        // And back again.
        o.router->setAdminUp(*o.router->interface("FastEthernet0/0"), true);
        QVERIFY(ml->setIpRouting(false).ok);
        const PktExport again = exportPacketTracer(o.t, *saved.document);
        QCOMPARE(configLines(again, "r"), router);
        QCOMPARE(configLines(again, "m"), core);
    }
    // Pairing: the DHCP relay is read, so it is written: added, changed and removed in place,
    // and read back.
    void writesHelperAddresses()
    {
        Opened o(fixture(natRouter()));
        Interface *lan = o.router->interface("FastEthernet0/0");
        o.router->setHelperAddress(*lan, ip("10.9.9.9"));
        PktExport added;
        o.save(&added);
        const QStringList withHelper = insertedBefore(natRouter(), " ip nat inside", {" ip helper-address 10.9.9.9"});
        QCOMPARE(configLines(added, "r"), withHelper);
        QCOMPARE(added.warnings, QStringList());
        Topology again;
        QVERIFY(importPacketTracerXml(added.xml, again).result.ok);
        bool found = false;
        for (const auto &d : again.devices()) {
            if (d->name == "Gateway") {
                const Interface *reread = d->interface("FastEthernet0/0");
                found = reread->hasHelper && reread->helperAddress == ip("10.9.9.9") && reread->extraConfig == QStringList({" ip nat inside", " duplex auto", " speed auto"});
            }
        }
        QVERIFY(found);

        o.router->setHelperAddress(*lan, ip("10.9.9.8"));
        const PktExport changed = exportPacketTracer(o.t, *added.document);
        QStringList moved = withHelper;
        moved.replace(moved.indexOf(" ip helper-address 10.9.9.9"), " ip helper-address 10.9.9.8");
        QCOMPARE(configLines(changed, "r"), moved);
        QCOMPARE(changed.warnings, QStringList());

        o.router->setHelperAddress(*lan, std::nullopt);
        const PktExport removed = exportPacketTracer(o.t, *changed.document);
        QCOMPARE(configLines(removed, "r"), natRouter());
        QCOMPARE(removed.warnings, QStringList());
    }
    // Pairing: a layer 2 switch's "ip default-gateway" (its default route) is written: added,
    // changed and removed, and read back.
    void writesTheSwitchDefaultGateway()
    {
        Opened o;
        const QStringList original = configLines(*o.original, "s");
        const Ipv4Network anywhere(Ipv4Address(), 0);
        QVERIFY(o.sw->addStaticRoute(anywhere, ip("10.0.0.1")).ok);
        PktExport added;
        o.save(&added);
        QStringList withGateway = original;
        withGateway.insert(withGateway.indexOf("end"), "ip default-gateway 10.0.0.1");
        QCOMPARE(configLines(added, "s"), withGateway);
        QCOMPARE(added.warnings, QStringList());
        Topology again;
        QVERIFY(importPacketTracerXml(added.xml, again).result.ok);
        bool found = false;
        for (const auto &d : again.devices()) {
            if (d->name == "Floor") {
                const auto *reread = dynamic_cast<const Router *>(d.get());
                found = reread && reread->staticRoutes().size() == 1 && reread->staticRoutes()[0].nextHop == ip("10.0.0.1")
                        && reread->extraConfig.isEmpty();
            }
        }
        QVERIFY(found);

        QVERIFY(o.sw->removeStaticRoute(anywhere, ip("10.0.0.1")));
        QVERIFY(o.sw->addStaticRoute(anywhere, ip("10.0.0.254")).ok);
        const PktExport changed = exportPacketTracer(o.t, *added.document);
        QStringList moved = withGateway;
        moved.replace(moved.indexOf("ip default-gateway 10.0.0.1"), "ip default-gateway 10.0.0.254");
        QCOMPARE(configLines(changed, "s"), moved);
        QCOMPARE(changed.warnings, QStringList());

        QVERIFY(o.sw->removeStaticRoute(anywhere, ip("10.0.0.254")));
        const PktExport removed = exportPacketTracer(o.t, *changed.document);
        QCOMPARE(configLines(removed, "s"), original);
        QCOMPARE(removed.warnings, QStringList());
    }
    void addsStaticRouteAfterTheLastRoute()
    {
        Opened o(fixture(natRouter()));
        QVERIFY(o.router->addStaticRoute(Ipv4Network(ip("10.20.0.0"), 16), ip("10.0.0.4")).ok);
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 1);
        QStringList expected = natRouter();
        expected.insert(expected.indexOf("ip route 192.168.2.0 255.255.255.0 10.0.0.3 ") + 1, "ip route 10.20.0.0 255.255.0.0 10.0.0.4");
        QCOMPARE(configLines(saved, "r"), expected);
        QCOMPARE(saved.warnings, QStringList());
    }
    void changesAndRemovesRoutesInPlace()
    {
        Opened o(fixture(natRouter()));
        QVERIFY(o.router->removeStaticRoute(Ipv4Network(ip("192.168.1.0"), 24), ip("10.0.0.2")));
        QVERIFY(o.router->removeStaticRoute(Ipv4Network(ip("192.168.2.0"), 24), ip("10.0.0.3")));
        QVERIFY(o.router->addStaticRoute(Ipv4Network(ip("192.168.2.0"), 24), ip("10.0.0.5")).ok);
        PktExport saved;
        o.save(&saved);
        QStringList expected = natRouter();
        expected.removeOne("ip route 192.168.1.0 255.255.255.0 10.0.0.2");
        expected.replace(expected.indexOf("ip route 192.168.2.0 255.255.255.0 10.0.0.3 "), "ip route 192.168.2.0 255.255.255.0 10.0.0.5");
        QCOMPARE(configLines(saved, "r"), expected);
    }
    void readdressingKeepsTheNatLine()
    {
        Opened o(fixture(natRouter()));
        QVERIFY(o.router->setInterfaceAddress(*o.router->interface("FastEthernet0/0"), ip("10.0.0.254"), 24).ok);
        PktExport saved;
        const QStringList diff = o.save(&saved);
        QCOMPARE(diff.size(), 2); // the PORT's IP and the address line
        QCOMPARE(diff.filter("/RUNNINGCONFIG").size(), 1);
        QStringList expected = natRouter();
        expected.replace(expected.indexOf(" ip address 10.0.0.1 255.255.255.0"), " ip address 10.0.0.254 255.255.255.0");
        QCOMPARE(configLines(saved, "r"), expected);
        QCOMPARE(expected.mid(expected.indexOf("interface FastEthernet0/0"), 6),
                 QStringList({"interface FastEthernet0/0", " ip address 10.0.0.254 255.255.255.0", " ip nat inside", " duplex auto",
                              " speed auto", "!"}));
    }
    void removesADeletedSubinterface()
    {
        Opened o(fixture(natRouter()));
        o.router->removeSubinterface(*o.router->interface("FastEthernet0/0.10"));
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 4);
        QStringList expected = natRouter();
        const int at = int(expected.indexOf("interface FastEthernet0/0.10"));
        expected.remove(at, 4); // the header, two lines and its "!"
        QCOMPARE(configLines(saved, "r"), expected);
    }
    void addsASubinterfaceAfterItsSiblings()
    {
        Opened o(fixture(natRouter()));
        Interface *sub = nullptr;
        QVERIFY(o.router->addSubinterface(*o.router->interface("FastEthernet0/0"), 20, &sub).ok);
        QVERIFY(o.router->setEncapsulation(*sub, 20).ok);
        QVERIFY(o.router->setInterfaceAddress(*sub, ip("10.20.0.1"), 24).ok);
        PktExport saved;
        QCOMPARE(o.save(&saved).size(), 4);
        // Packet Tracer lists subinterfaces right after their port: after Fa0/0.10, before Fa0/1,
        // the serial ports and Vlan1.
        QCOMPARE(configLines(saved, "r"),
                 insertedBefore(natRouter(), "interface FastEthernet0/1",
                                {"interface FastEthernet0/0.20", " encapsulation dot1Q 20", " ip address 10.20.0.1 255.255.255.0", "!"}));
    }
    void poolsKeepLinesNetSimDoesNotKnow()
    {
        {
            Opened o(fixture(natRouter()));
            IosSession s(*o.router);
            for (const char *line : {"enable", "configure terminal", "ip dhcp pool LAN", "default-router 10.0.0.254", "dns-server 10.0.0.53", "end"})
                s.execute(line);
            PktExport saved;
            o.save(&saved);
            QStringList expected = insertedBefore(natRouter(), " domain-name lab.local", {" dns-server 10.0.0.53"});
            expected.replace(expected.indexOf(" default-router 10.0.0.1"), " default-router 10.0.0.254");
            QCOMPARE(configLines(saved, "r"), expected); // the domain name stays in the pool
        }
        {
            Opened o(fixture(natRouter()));
            QVERIFY(o.router->dhcpServer().removePool("LAN"));
            PktExport saved;
            o.save(&saved);
            QStringList expected = natRouter();
            expected.removeOne(" network 10.0.0.0 255.255.255.0");
            expected.removeOne(" default-router 10.0.0.1");
            QCOMPARE(configLines(saved, "r"), expected); // the pool keeps its domain name
        }
        {
            Opened o; // a pool with only lines NetSim owns disappears
            QVERIFY(o.router->dhcpServer().removePool("LAN"));
            PktExport saved;
            o.save(&saved);
            QStringList expected = plainRouter();
            expected.remove(expected.indexOf("ip dhcp pool LAN"), 4);
            QCOMPARE(configLines(saved, "r"), expected);
        }
    }
    void addsAPool()
    {
        Opened o(fixture(natRouter()));
        IosSession s(*o.router);
        for (const char *line : {"enable", "configure terminal", "ip dhcp pool GUEST", "network 10.10.0.0 255.255.255.0", "end"})
            s.execute(line);
        PktExport saved;
        o.save(&saved);
        QCOMPARE(configLines(saved, "r"),
                 insertedBefore(natRouter(), "ip cef", {"ip dhcp pool GUEST", " network 10.10.0.0 255.255.255.0", "!"}));
    }
    void switchVirtualInterfacesComeAndGo()
    {
        Opened o;
        const QStringList original = configLines(*o.original, "s");
        QVERIFY(o.sw->createVlan(10, "Sales").ok);
        QVERIFY(o.sw->createVlanInterface(10).ok);
        PktExport saved;
        o.save(&saved);
        QStringList expected = original;
        expected.insert(expected.indexOf("end"), "interface Vlan10");
        expected.insert(expected.indexOf("end"), " no ip address");
        expected.insert(expected.indexOf("end"), "!");
        QCOMPARE(configLines(saved, "s"), expected); // no "vlan 10": Packet Tracer keeps VLANs in VLANS
        o.sw->removeVlanInterface(10);
        const PktExport again = exportPacketTracer(o.t, *saved.document);
        QCOMPARE(configLines(again, "s"), original);
    }
    void startupConfigIsNeverTouched()
    {
        Opened o(fixture(natRouter()));
        IosSession s(*o.router);
        for (const char *line : {"enable", "configure terminal", "hostname R1", "ip route 10.30.0.0 255.255.0.0 10.0.0.9", "end"})
            s.execute(line);
        QVERIFY(o.router->setInterfaceAddress(*o.router->interface("FastEthernet0/0"), ip("10.0.0.254"), 24).ok);
        o.router->removeSubinterface(*o.router->interface("FastEthernet0/0.10"));
        PktExport saved;
        o.save(&saved);
        QVERIFY(configLines(saved, "r") != natRouter());
        QCOMPARE(configLines(saved, "r", u"STARTUPCONFIG"), natRouter());
    }
    // A line NetSim must remove but cannot find is reported, not guessed.
    void reportsLinesItCannotFind()
    {
        Opened o(fixture(natRouter()));
        ptxml::Element *config = o.import.document->device("r")->child(u"ENGINE")->child(u"RUNNINGCONFIG");
        for (ptxml::Element *line : config->all(u"LINE")) {
            if (line->text == "ip route 192.168.1.0 255.255.255.0 10.0.0.2")
                line->text = "ip route 192.168.1.0 255.255.255.0 FastEthernet0/0 10.0.0.2"; // spelled another way
        }
        QVERIFY(o.router->removeStaticRoute(Ipv4Network(ip("192.168.1.0"), 24), ip("10.0.0.2")));
        PktExport saved;
        o.save(&saved);
        QCOMPARE(saved.warnings,
                 QStringList({"Gateway: \"ip route 192.168.1.0 255.255.255.0 10.0.0.2\" is not in the file's running configuration "
                              "as NetSim wrote it; if Packet Tracer spells it differently, it is still there"}));
        QVERIFY(configLines(saved, "r").contains("ip route 192.168.1.0 255.255.255.0 FastEthernet0/0 10.0.0.2"));
    }
    // A route with more than a next hop (a distance, "permanent", a name, a tag) is not one of
    // NetSim's routes: it is kept as text, where it is, and never half applied.
    void routesWithMoreThanANextHopAreKept()
    {
        const QStringList odd = {"ip route 10.1.0.0 255.255.0.0 10.0.0.2 200", "ip route 10.2.0.0 255.255.0.0 10.0.0.2 permanent",
                                 "ip route 10.3.0.0 255.255.0.0 10.0.0.2 name WAN", "ip route 10.4.0.0 255.255.0.0 10.0.0.2 tag 5"};
        const QStringList router = insertedBefore(natRouter(), "ip route 192.168.1.0 255.255.255.0 10.0.0.2", odd);
        Opened o(fixture(router));
        QVERIFY(o.router);
        QStringList routes;
        for (const Route &route : o.router->staticRoutes())
            routes << route.network.toString() + " " + route.nextHop.toString();
        QCOMPARE(routes, QStringList({"192.168.1.0/24 10.0.0.2", "192.168.2.0/24 10.0.0.3"}));
        for (const QString &line : odd) {
            QVERIFY2(o.router->extraConfig.contains(line), qPrintable(line));
            const QString warning = QString("Gateway: route \"%1\" is kept but not simulated (NetSim's routes have no distance, "
                                            "name, tag or permanent flag)")
                                        .arg(line);
            QVERIFY2(o.import.warnings.contains(warning), qPrintable(o.import.warnings.join("\n")));
        }
        PktExport same;
        QCOMPARE(o.save(&same), QStringList());
        // A route NetSim adds for one of those networks is a route of its own; the kept ones stay.
        QVERIFY(o.router->addStaticRoute(Ipv4Network(ip("10.1.0.0"), 16), ip("10.0.0.9")).ok);
        QVERIFY(o.router->removeStaticRoute(Ipv4Network(ip("192.168.1.0"), 24), ip("10.0.0.2")));
        PktExport saved;
        o.save(&saved);
        QStringList expected = router; // the new route where the removed one was
        expected.replace(expected.indexOf("ip route 192.168.1.0 255.255.255.0 10.0.0.2"), "ip route 10.1.0.0 255.255.0.0 10.0.0.9");
        QCOMPARE(configLines(saved, "r"), expected);
        QCOMPARE(saved.warnings, QStringList());
    }
    // A pool with two default routers (or DNS servers) is not one NetSim represents: the line
    // is kept in its pool, not cut to its first address.
    void poolLinesWithSeveralAddressesAreKept()
    {
        QStringList router = natRouter();
        router.replace(router.indexOf(" default-router 10.0.0.1"), " default-router 10.0.0.1 10.0.0.2");
        router.insert(router.indexOf(" domain-name lab.local"), " dns-server 10.0.0.53 10.0.0.54");
        Opened o(fixture(router));
        QVERIFY(o.router);
        const DhcpPool *pool = o.router->dhcpServer().pool("LAN");
        QVERIFY(pool);
        QVERIFY(pool->hasNetwork);
        QVERIFY(pool->defaultRouter.isNull());
        QVERIFY(pool->dnsServer.isNull());
        QCOMPARE(o.router->extraConfig.mid(o.router->extraConfig.indexOf("ip dhcp pool LAN"), 4),
                 QStringList({"ip dhcp pool LAN", " default-router 10.0.0.1 10.0.0.2", " dns-server 10.0.0.53 10.0.0.54",
                              " domain-name lab.local"}));
        for (const QString &line : {"default-router 10.0.0.1 10.0.0.2", "dns-server 10.0.0.53 10.0.0.54"}) {
            const QString warning = QString("Gateway: DHCP pool LAN: \"%1\" is kept but not simulated (NetSim takes one address there)")
                                        .arg(line);
            QVERIFY2(o.import.warnings.contains(warning), qPrintable(o.import.warnings.join("\n")));
        }
        QCOMPARE(o.save(), QStringList());
    }
    void mergeAnchorsNewGlobals()
    {
        const QStringList file = {"hostname R", "!", "interface FastEthernet0/0", " no ip address", "!", "ip classless", "!",
                                  "line con 0", "!", "end"};
        const std::vector<ConfigBlock> before = {{"", {"hostname R"}}, {"interface FastEthernet0/0", {" no ip address"}}};
        std::vector<ConfigBlock> after = before;
        after[0].lines << "ip route 10.0.0.0 255.0.0.0 1.1.1.1" << "ip dhcp excluded-address 10.0.0.1" << "ip routing";
        const auto config = configElement(file);
        QStringList unmatched;
        mergeRunningConfig(*config, before, after, &unmatched);
        QCOMPARE(unmatched, QStringList());
        // "ip routing" near the top, as Packet Tracer prints it: after "hostname" when there is no
        // "ip cef" line. The first DHCP line after the "!" that follow the hostname.
        QCOMPARE(lineTexts(*config),
                 QStringList({"hostname R", "ip routing", "!", "ip dhcp excluded-address 10.0.0.1", "!", "interface FastEthernet0/0",
                              " no ip address", "!", "ip classless", "ip route 10.0.0.0 255.0.0.0 1.1.1.1", "!", "line con 0", "!",
                              "end"}));
        // With "no ip cef", right after it (before "no ipv6 cef").
        std::vector<ConfigBlock> routing = before;
        routing[0].lines << "ip routing";
        const auto cef = configElement({"hostname R", "!", "no ip cef", "!", "no ipv6 cef", "!", "line con 0", "!", "end"});
        mergeRunningConfig(*cef, before, routing);
        QCOMPARE(lineTexts(*cef), QStringList({"hostname R", "!", "no ip cef", "ip routing", "!", "no ipv6 cef", "!", "line con 0", "!", "end"}));
        const auto ipv6 = configElement({"hostname R", "!", "no ipv6 cef", "!", "line con 0", "!", "end"});
        mergeRunningConfig(*ipv6, before, routing);
        QCOMPARE(lineTexts(*ipv6), QStringList({"hostname R", "!", "no ipv6 cef", "ip routing", "!", "line con 0", "!", "end"}));
        // Equal configurations: nothing is touched.
        const auto same = configElement(file);
        mergeRunningConfig(*same, before, before);
        QCOMPARE(lineTexts(*same), file);
        // A removed line the file does not have.
        const auto missing = configElement(file);
        std::vector<ConfigBlock> fewer = before;
        fewer[1].lines.clear();
        std::vector<ConfigBlock> more = before;
        more[1].lines = QStringList({" no ip address", " shutdown"});
        mergeRunningConfig(*missing, more, fewer, &unmatched);
        QCOMPARE(unmatched, QStringList({"interface FastEthernet0/0: shutdown"}));
    }
    // The first DHCP lines of a router go where Packet Tracer puts them (a 9.0.1 re-save): four
    // "!" after the hostname, the exclusions, a "!", the pool and a "!" after it.
    void firstDhcpLinesGoWherePacketTracerPutsThem()
    {
        const QStringList file = {"no service password-encryption", "!", "hostname Router", "!", "!", "!", "!", "!", "!", "!", "!",
                                  "ip cef", "no ipv6 cef", "!", "line con 0", "!", "end"};
        const std::vector<ConfigBlock> before = {{"", {"hostname Router"}}};
        std::vector<ConfigBlock> after = before;
        after[0].lines << "ip dhcp excluded-address 10.0.0.1 10.0.0.9";
        after.push_back({"ip dhcp pool LAN", {" network 10.0.0.0 255.255.255.0", " default-router 10.0.0.1"}});
        const auto config = configElement(file);
        QStringList unmatched;
        mergeRunningConfig(*config, before, after, &unmatched);
        QCOMPARE(unmatched, QStringList());
        QCOMPARE(lineTexts(*config),
                 QStringList({"no service password-encryption", "!", "hostname Router", "!", "!", "!", "!",
                              "ip dhcp excluded-address 10.0.0.1 10.0.0.9", "!", "ip dhcp pool LAN", " network 10.0.0.0 255.255.255.0",
                              " default-router 10.0.0.1", "!", "!", "!", "!", "ip cef", "no ipv6 cef", "!", "line con 0", "!",
                              "end"}));
        // A pool alone.
        std::vector<ConfigBlock> pool = before;
        pool.push_back(after[1]);
        const auto alone = configElement(file);
        mergeRunningConfig(*alone, before, pool);
        QCOMPARE(lineTexts(*alone),
                 QStringList({"no service password-encryption", "!", "hostname Router", "!", "!", "!", "!", "ip dhcp pool LAN",
                              " network 10.0.0.0 255.255.255.0", " default-router 10.0.0.1", "!", "!", "!", "!", "!", "ip cef",
                              "no ipv6 cef", "!", "line con 0", "!", "end"}));
        // Fewer "!" than four: right after them, with a "!" between the exclusions and what follows.
        std::vector<ConfigBlock> excluded = before;
        excluded[0].lines << "ip dhcp excluded-address 10.0.0.1";
        const auto tight = configElement({"hostname Router", "!", "ip cef", "end"});
        mergeRunningConfig(*tight, before, excluded);
        QCOMPARE(lineTexts(*tight), QStringList({"hostname Router", "!", "ip dhcp excluded-address 10.0.0.1", "!", "ip cef", "end"}));
    }
    // A new " shutdown" goes last in its block, after the kept " duplex auto" / " speed auto", as
    // Packet Tracer writes it (its PT8200 re-save, STOP 4).
    void newShutdownGoesLastInItsBlock()
    {
        const QStringList file = {"hostname R", "!", "interface GigabitEthernet0/0/0", " no ip address", " duplex auto", " speed auto",
                                  "!", "end"};
        const std::vector<ConfigBlock> before = {{"", {"hostname R"}}, {"interface GigabitEthernet0/0/0", {" no ip address"}}};
        std::vector<ConfigBlock> after = before;
        after[1].lines << " shutdown";
        const auto config = configElement(file);
        QStringList unmatched;
        mergeRunningConfig(*config, before, after, &unmatched);
        QCOMPARE(unmatched, QStringList());
        QCOMPARE(lineTexts(*config), QStringList({"hostname R", "!", "interface GigabitEthernet0/0/0", " no ip address", " duplex auto",
                                                  " speed auto", " shutdown", "!", "end"}));
    }
    // An old line the file spells differently stays; the new line of its kind goes after the
    // last line of that kind, so it is the one IOS applies last.
    void mergePlacesNewLinesAfterUnmatchedOnes()
    {
        const QStringList file = {"hostname R", "!", "interface FastEthernet0/0", " ip address 10.0.0.1 255.255.255.0", " ip nat inside",
                                  " duplex auto", "!", "end"};
        const std::vector<ConfigBlock> before = {{"", {"hostname R"}}, {"interface FastEthernet0/0", {" ip address 10.0.0.9 255.255.255.0"}}};
        std::vector<ConfigBlock> after = before;
        after[1].lines = QStringList({" description up", " ip address 10.0.0.5 255.255.255.0"});
        const auto config = configElement(file);
        QStringList unmatched;
        mergeRunningConfig(*config, before, after, &unmatched);
        QCOMPARE(unmatched, QStringList({"interface FastEthernet0/0: ip address 10.0.0.9 255.255.255.0"}));
        QCOMPARE(lineTexts(*config),
                 QStringList({"hostname R", "!", "interface FastEthernet0/0", " description up", " ip address 10.0.0.1 255.255.255.0",
                              " ip address 10.0.0.5 255.255.255.0", " ip nat inside", " duplex auto", "!", "end"}));
        // Globals too: a hostname the file does not have as NetSim wrote it.
        std::vector<ConfigBlock> renamed = before;
        renamed[0].lines = QStringList({"hostname R2"});
        const auto names = configElement({"hostname  Other", "!", "ip classless", "hostname R3", "!", "end"});
        unmatched.clear();
        mergeRunningConfig(*names, before, renamed, &unmatched);
        QCOMPARE(unmatched, QStringList({"hostname R"}));
        QCOMPARE(lineTexts(*names), QStringList({"hostname  Other", "!", "ip classless", "hostname R3", "hostname R2", "!", "end"}));
    }
    // A new card's blocks go where Packet Tracer put them in missing_devices.pkt "Router0" (a 1941
    // with HWIC-1GE-SFP in slot 0 and HWIC-2T in slot 1): after the built-in ports, before Vlan1.
    void insertsBlocksInPortOrder()
    {
        const auto tpl = m_library.deviceTemplate("Router", "1941");
        QVERIFY(tpl);
        const auto config = tpl->device->child(u"ENGINE")->child(u"RUNNINGCONFIG")->clone();
        const QStringList before = lineTexts(*config);
        QStringList headers;
        for (const QString &line : before)
            if (line.startsWith("interface "))
                headers << line;
        QCOMPARE(headers, QStringList({"interface GigabitEthernet0/0", "interface GigabitEthernet0/1", "interface Vlan1"}));

        const QStringList portOrder = {"GigabitEthernet0/0", "GigabitEthernet0/1", "GigabitEthernet0/0/0", "Serial0/1/0", "Serial0/1/1"};
        const QStringList serial = {" no ip address", " clock rate 2000000", " shutdown"};
        insertInterfaceBlocks(*config,
                              {{"interface GigabitEthernet0/0/0", {" no ip address", " shutdown"}},
                               {"interface Serial0/1/0", serial},
                               {"interface Serial0/1/1", serial}},
                              portOrder);
        const QStringList packetTracer = {
            "interface GigabitEthernet0/1", " no ip address", " duplex auto", " speed auto", " shutdown", "!",
            "interface GigabitEthernet0/0/0", " no ip address", " shutdown", "!",
            "interface Serial0/1/0", " no ip address", " clock rate 2000000", " shutdown", "!",
            "interface Serial0/1/1", " no ip address", " clock rate 2000000", " shutdown", "!",
            "interface Vlan1"};
        const QStringList after = lineTexts(*config);
        const int from = int(after.indexOf("interface GigabitEthernet0/1"));
        QCOMPARE(after.mid(from, packetTracer.size()), packetTracer);
        QCOMPARE(after.size(), before.size() + 14);

        // Blocks the file already has are left alone.
        insertInterfaceBlocks(*config, {{"interface Serial0/1/0", {" no ip address"}}}, portOrder);
        QCOMPARE(lineTexts(*config), after);

        // Removing them restores the template's configuration, with sub-interfaces.
        insertInterfaceBlocks(*config, {{"interface Serial0/1/0.5", {" encapsulation frame-relay"}}}, portOrder);
        QVERIFY(lineTexts(*config).contains("interface Serial0/1/0.5"));
        removeInterfaceBlocks(*config, {"GigabitEthernet0/0/0", "Serial0/1/0", "Serial0/1/1"});
        QCOMPARE(lineTexts(*config), before);
    }
    // ---- cables, deletions, refusals ----
    void importerKeepsCableSnapshots()
    {
        Opened o(fixture(plainRouter(), moreAroundTheRouter()));
        QVERIFY(o.router && o.branch);
        const PktDocument &doc = *o.import.document;
        QCOMPARE(doc.linkSnapshot.size(), doc.linkKey.size());
        QCOMPARE(doc.linkKey.size(), qsizetype(5)); // the power cable has an end NetSim does not show
        const auto snapshotOf = [&](const Interface *port) { return doc.linkSnapshot.value(port->link->id); };
        const OwnedLink copper = snapshotOf(o.router->interface("FastEthernet0/0"));
        QVERIFY(copper.key == (PtLinkKey{"r", "FastEthernet0/0", "s", "FastEthernet0/1"}));
        QCOMPARE(copper.medium, QString("eCopper"));
        QCOMPARE(copper.cableType, QString("eStraightThrough"));
        const OwnedLink serial = snapshotOf(o.router->interface("Serial0/0/1"));
        QCOMPARE(serial.medium, QString("eSerial"));
        QCOMPARE(serial.cableType, QString());
        const OwnedLink console = snapshotOf(o.router->interface("Console"));
        QCOMPARE(console.medium, QString("eConsole"));
        QVERIFY(console.key == (PtLinkKey{"p0", "RS 232", "r", "Console"}));
        // Nothing edited: nothing written.
        PktExport saved;
        QCOMPARE(o.save(&saved), QStringList());
        QCOMPARE(saved.warnings, QStringList());
    }
    void removesACable()
    {
        Opened o;
        Link *cable = o.router->interface("FastEthernet0/0")->link;
        const int id = cable->id;
        o.t.removeLink(id);
        PktExport saved;
        const QStringList diff = o.save(&saved);
        QCOMPARE(diff.size(), 1);
        QCOMPARE(diff[0], QString("PACKETTRACER5/NETWORK/LINKS/LINK[0]: removed"));
        QCOMPARE(saved.document->root->child(u"NETWORK")->child(u"LINKS")->all(u"LINK").size(), size_t(2));
        QVERIFY(!saved.document->link(PtLinkKey{"r", "FastEthernet0/0", "s", "FastEthernet0/1"}));
        QVERIFY(!saved.document->linkKey.contains(id));
        QVERIFY(!saved.document->linkSnapshot.contains(id));
        QCOMPARE(saved.warnings, QStringList());
        const PktExport again = exportPacketTracer(o.t, *saved.document);
        QCOMPARE(ptxml::diff(*saved.document->root, *again.document->root), QStringList());
    }
    void changesTheCableType()
    {
        Opened o;
        Link *cable = o.router->interface("FastEthernet0/0")->link;
        QVERIFY(o.t.setLinkCable(cable->id, CableType::CopperCross).ok);
        PktExport saved;
        const QStringList diff = o.save(&saved);
        QCOMPARE(diff.size(), 2); // the cable type and Packet Tracer's colour for it
        const ptxml::Element *link = saved.document->link(PtLinkKey{"r", "FastEthernet0/0", "s", "FastEthernet0/1"});
        QVERIFY(link);
        QCOMPARE(link->textOf(u"TYPE"), QString("eCopper"));
        QCOMPARE(link->child(u"CABLE")->textOf(u"TYPE"), QString("eCrossOver"));
        QCOMPARE(link->child(u"CABLE")->textOf(u"GEO_VIEW_COLOR"), QString("#f7990d"));
        QCOMPARE(saved.document->linkSnapshot.value(cable->id).cableType, QString("eCrossOver"));
        const PktExport again = exportPacketTracer(o.t, *saved.document);
        QCOMPARE(ptxml::diff(*saved.document->root, *again.document->root), QStringList());
    }
    void writesNewCables()
    {
        Opened o(fixture(plainRouter(), moreAroundTheRouter()));
        QVERIFY(o.t.connect(*o.router->interface("Serial0/0/0"), *o.branch->interface("Serial0/0/1"), CableType::Serial).ok);
        QVERIFY(o.t.connect(*o.router->interface("FastEthernet0/1"), *o.branch->interface("FastEthernet0/0"), CableType::CopperCross).ok);
        PktExport saved;
        const QStringList diff = o.save(&saved);
        QCOMPARE(diff.size(), 2);
        QCOMPARE(saved.warnings, QStringList());
        const ptxml::Element *serial = saved.document->link(PtLinkKey{"r", "Serial0/0/0", "r2", "Serial0/0/1"});
        QVERIFY(serial);
        QCOMPARE(serial->textOf(u"TYPE"), QString("eSerial"));
        // As Packet Tracer 9 writes serial cables: no cable type, the DCE end named.
        QCOMPARE(cableFields(*serial),
                 QStringList({"LENGTH=1", "FUNCTIONAL=true", "FROM=r", "PORT=Serial0/0/0", "TO=r2", "PORT=Serial0/0/1",
                              "FROM_DEVICE_MEM_ADDR=4237498880", "TO_DEVICE_MEM_ADDR=4237500000", "FROM_PORT_MEM_ADDR=0",
                              "TO_PORT_MEM_ADDR=0", "GEO_VIEW_COLOR=#1e59a5", "IS_MANAGED_IN_RACK_VIEW=false", "DCEDEV=r",
                              "DCEPORT=Serial0/0/0"}));
        const ptxml::Element *copper = saved.document->link(PtLinkKey{"r", "FastEthernet0/1", "r2", "FastEthernet0/0"});
        QVERIFY(copper);
        QCOMPARE(copper->textOf(u"TYPE"), QString("eCopper"));
        QCOMPARE(cableFields(*copper),
                 QStringList({"LENGTH=1", "FUNCTIONAL=true", "FROM=r", "PORT=FastEthernet0/1", "TO=r2", "PORT=FastEthernet0/0",
                              "FROM_DEVICE_MEM_ADDR=4237498880", "TO_DEVICE_MEM_ADDR=4237500000", "FROM_PORT_MEM_ADDR=0",
                              "TO_PORT_MEM_ADDR=0", "GEO_VIEW_COLOR=#f7990d", "IS_MANAGED_IN_RACK_VIEW=false", "TYPE=eCrossOver"}));
        // Appended to LINKS, and known from now on.
        const auto links = saved.document->root->child(u"NETWORK")->child(u"LINKS")->all(u"LINK");
        QCOMPARE(links.size(), size_t(8));
        QCOMPARE(links[6], serial);
        const int id = o.router->interface("Serial0/0/0")->link->id;
        QVERIFY(saved.document->linkKey.value(id) == (PtLinkKey{"r", "Serial0/0/0", "r2", "Serial0/0/1"}));
        QCOMPARE(saved.document->linkSnapshot.value(id).medium, QString("eSerial"));
        const PktExport again = exportPacketTracer(o.t, *saved.document);
        QCOMPARE(ptxml::diff(*saved.document->root, *again.document->root), QStringList());
        // The file opens again with the cables.
        Topology reopened;
        const PktImport imported = importPacketTracerXml(saved.xml, reopened);
        QVERIFY(imported.result.ok);
        QCOMPARE(imported.document->linkKey.size(), qsizetype(7));
    }
    // Review Focus 5.
    void deletingADeviceRemovesEverythingNamingIt()
    {
        Opened o(fixture(plainRouter(), moreAroundTheRouter()));
        const int id = o.router->id();
        // SAVE_REF_ID, PHYSICAL, 4 LINKs (FROM/TO/DCEDEV: 5), the NODE, 2 PDUs, 2 geographic lines
        QCOMPARE(mentions(*o.original, "r", "{router}").size(), 12);
        o.t.removeDevice(id);
        PktExport saved;
        o.save(&saved);
        QCOMPARE(saved.warnings, QStringList());
        const ptxml::Element &root = *saved.document->root;
        QCOMPARE(mentions(root, "r", "{router}"), QStringList());
        QVERIFY(!saved.document->device("r"));
        QCOMPARE(root.child(u"NETWORK")->child(u"DEVICES")->all(u"DEVICE").size(), size_t(6)); // PD0 stays
        QCOMPARE(root.child(u"NETWORK")->child(u"LINKS")->all(u"LINK").size(), size_t(2));      // PC0 and PC1 to the switch
        QCOMPARE(countAll(root, u"GEOCONNECTIONITEM"), 1);
        QCOMPARE(root.child(u"SCENARIOSET")->child(u"SCENARIO")->all(u"PDU").size(), size_t(1));
        QVERIFY(nodeNamed(root, "{router2}"));
        // Its external port settings go too (they name it by its name), so the file stays consistent.
        QStringList contexts;
        for (const ptxml::Element *context : root.child(u"EXT_PORT_MGR")->all(u"CONTEXT"))
            contexts << context->textOf(u"DEV_NAME");
        QCOMPARE(contexts, QStringList{"Floor"});
        QVERIFY(!saved.document->deviceRef.contains(id));
        QVERIFY(!saved.document->snapshot.contains(id));
        for (const PtLinkKey &key : saved.document->linkKey)
            QVERIFY(key.fromRef != "r" && key.toRef != "r");
        QCOMPARE(saved.document->linkSnapshot.size(), saved.document->linkKey.size());
        const PktExport again = exportPacketTracer(o.t, *saved.document);
        QVERIFY(again.result.ok);
        QCOMPARE(ptxml::diff(root, *again.document->root), QStringList());
    }
    // An industrial control panel (a physical container) lists the devices mounted on it in
    // ICP_ITEMS by their NODE's UUID (PO_UUID, ID); a deleted device leaves no such item.
    void deletingADeviceRemovesItsControlPanelItems()
    {
        const auto item = [](const QString &type, const QString &po, const QString &id) {
            return QString("<ICP_ITEM><TYPE>%1</TYPE><PM_PATH/><X_Y>0.1_0.2</X_Y><PO_UUID>%2</PO_UUID><ID>%3</ID>"
                           "<MOUNT_X_Y>-1_-1</MOUNT_X_Y></ICP_ITEM>")
                .arg(type, po, id);
        };
        Extras e;
        e.nodes = QString("<NODE><TYPE>13</TYPE><NAME>Panel</NAME><CHILDREN/><UUID_STR>{panel}</UUID_STR><ICP_ITEMS>%1%2%3%4</ICP_ITEMS></NODE>")
                      .arg(item("1", "{router}", "{router}"), item("3", "", "{din}"), item("1", "", "{router}"),
                           item("1", "{switch}", "{switch}"));
        Opened o(fixture(plainRouter(), e));
        QCOMPARE(countAll(*o.original, u"ICP_ITEM"), 4);
        o.t.removeDevice(o.router->id());
        PktExport saved;
        o.save(&saved);
        QCOMPARE(saved.warnings, QStringList());
        const ptxml::Element &root = *saved.document->root;
        QCOMPARE(mentions(root, "r", "{router}"), QStringList());
        QStringList left;
        for (const ptxml::Element *kept : nodeNamed(root, "{panel}")->child(u"ICP_ITEMS")->all(u"ICP_ITEM"))
            left << kept->textOf(u"ID");
        QCOMPARE(left, QStringList({"{din}", "{switch}"}));
    }
    // ---- module changes (design §6) ----
    void everyModuleFitSurvivesAReimport_data()
    {
        QTest::addColumn<QString>("model");
        QTest::addColumn<int>("slot");
        QTest::addColumn<QString>("module");
        for (const DeviceModel &model : deviceModels()) {
            if (!model.inPtLibrary)
                continue;
            for (int slot = 0; slot < model.slotCount(); ++slot) {
                for (const ModuleSpec *module : offeredModulesFor(model, slot)) {
                    const QString row = QString("%1 slot %2 %3").arg(model.id, model.moduleSlots[size_t(slot)].label, module->id);
                    QTest::newRow(qPrintable(row)) << model.id << slot << module->id;
                }
            }
        }
    }
    void everyModuleFitSurvivesAReimport()
    {
        QFETCH(QString, model);
        QFETCH(int, slot);
        QFETCH(QString, module);
        Topology t;
        Device *dev = addModel(t, model, "N1");
        QVERIFY(dev);
        const Result fitted = t.setModule(*dev, slot, module);
        QVERIFY2(fitted.ok, qPrintable(fitted.error));
        PtIds ids(7);
        const PktExport out = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(out.result.ok, qPrintable(out.result.error));
        QCOMPARE(out.warnings, QStringList());
        QCOMPARE(consistencyOf(out), QStringList());

        Topology reopened;
        QVERIFY(importPacketTracerXml(out.xml, reopened).result.ok);
        QCOMPARE(reopened.devices().size(), size_t(1));
        const Device &back = *reopened.devices().front();
        QCOMPARE(back.moduleInSlot(slot), module);
        QCOMPARE(portNamesOf(back), portNamesOf(*dev));

        ptxml::Element *device = deviceNamed(*out.document->root, "N1");
        QVERIFY(device);
        // Serial ports take the first built-in Ethernet port's MAC; Router-PT, which has no built-in
        // ports, its first Ethernet port's (design §3).
        QString firstEthernet, firstBuiltIn;
        for (const PtPortRef &ref : ptPortNames(*device->child(u"ENGINE"))) {
            const QString mac = ref.port->textOf(u"MACADDRESS");
            if (isSerial(ref) || mac.isEmpty())
                continue;
            if (firstEthernet.isEmpty())
                firstEthernet = mac;
            if (firstBuiltIn.isEmpty() && ref.slotIndex < 0)
                firstBuiltIn = mac;
        }
        if (!firstBuiltIn.isEmpty())
            firstEthernet = firstBuiltIn;
        const ptxml::Element *config = device->child(u"ENGINE")->child(u"RUNNINGCONFIG");
        const QStringList lines = config ? lineTexts(*config) : QStringList();
        const std::vector<PtPortRef> card = slotPorts(*device, slot);
        QVERIFY(!card.empty());
        for (const PtPortRef &ref : card) {
            if (isSerial(ref)) {
                QVERIFY(!firstEthernet.isEmpty());
                QCOMPARE(ref.port->textOf(u"MACADDRESS"), firstEthernet);
            }
            if (!lines.isEmpty()) // IOS models
                QVERIFY2(lines.contains("interface " + ref.name), qPrintable(ref.name + " in:\n" + lines.join('\n')));
        }
    }
    // NetSim's values are written over the fresh card (design §6 step 6): an address on the replaced
    // card's port, and Packet Tracer's default clock rate (as on its own fitted cards, STOP 4) on
    // the card fitted into the empty slot.
    void importedRouterTakesACard()
    {
        Opened o;
        QVERIFY(o.t.setModule(*o.router, 0, "WIC-1T").ok);
        QVERIFY(o.t.setModule(*o.router, 1, "WIC-1T").ok);
        IosSession s(*o.router);
        for (const char *line :
             {"enable", "configure terminal", "interface Serial0/0/0", "ip address 192.168.5.1 255.255.255.252", "no shutdown", "end"})
            s.execute(line);
        PtIds ids(7);
        const PktExport saved = exportPacketTracer(o.t, *o.import.document, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        Topology reopened;
        QVERIFY(importPacketTracerXml(saved.xml, reopened).result.ok);
        const Device *gateway = deviceNamed(reopened, "Gateway");
        QVERIFY(gateway);
        QCOMPARE(gateway->moduleInSlot(0), QString("WIC-1T"));
        QCOMPARE(gateway->moduleInSlot(1), QString("WIC-1T"));
        QVERIFY(!gateway->interface("Serial0/0/1"));
        QCOMPARE(portNamesOf(*gateway), portNamesOf(*o.router));
        const Interface *serial = gateway->interface("Serial0/0/0");
        QVERIFY(serial && serial->hasAddress && serial->adminUp);
        QCOMPARE(serial->address, ip("192.168.5.1"));
        QCOMPARE(serial->prefix, 30);
        QCOMPARE(serial->clockRate, quint32(2000000));
        QCOMPARE(gateway->interface("Serial0/1/0")->clockRate, quint32(2000000));
        const QStringList lines = configLines(saved, "r");
        const int block = int(lines.indexOf("interface Serial0/1/0"));
        QVERIFY(block >= 0);
        QCOMPARE(lines.mid(block, 5), QStringList({"interface Serial0/1/0", " no ip address", " clock rate 2000000", " shutdown", "!"}));
        for (const PtPortRef &ref : ptPortNames(*deviceElement(saved, "r")->child(u"ENGINE"))) {
            if (ref.name.startsWith("Serial")) {
                QCOMPARE(ref.port->textOf(u"CLOCKRATEFLAG"), QString("true"));
                QCOMPARE(ref.port->textOf(u"CLOCKRATE"), QString("2000000"));
            }
        }
        QCOMPARE(ownedState(*gateway).config, ownedState(*o.router).config);
    }
    void removingAModuleRemovesItsBlocksAndCables()
    {
        Topology t;
        Device *r1 = addModel(t, "2911", "R1", 150, 150);
        Device *r2 = addModel(t, "2911", "R2", 450, 150);
        QVERIFY(r1 && r2);
        QVERIFY(t.setModule(*r1, 3, "HWIC-2T").ok);
        QVERIFY(t.setModule(*r2, 3, "HWIC-2T").ok);
        QVERIFY(t.connect(*r1->interface("Serial0/3/0"), *r2->interface("Serial0/3/0")).ok);
        PtIds ids(7);
        const PktExport scratch = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(scratch.result.ok, qPrintable(scratch.result.error));
        QCOMPARE(scratch.warnings, QStringList());
        QCOMPARE(countAll(*scratch.document->root, u"LINK"), 1);

        Topology opened;
        const PktImport import = importPacketTracerXml(scratch.xml, opened);
        QVERIFY2(import.result.ok, qPrintable(import.result.error));
        Device *router = deviceNamed(opened, "R1");
        QVERIFY(router && router->interface("Serial0/3/0") && router->interface("Serial0/3/0")->link);
        QVERIFY(opened.setModule(*router, 3, QString()).ok);
        const PktExport without = exportPacketTracer(opened, *import.document, 0, nullptr);
        PtTemplateLibrary lib({libraryFolder()});
        const PktExport with = exportPacketTracer(opened, *import.document, 0, &lib);
        QVERIFY2(without.result.ok, qPrintable(without.result.error));
        QVERIFY2(with.result.ok, qPrintable(with.result.error));
        QVERIFY(!lib.loaded());
        QCOMPARE(without.warnings, QStringList());
        QCOMPARE(with.warnings, QStringList());
        QVERIFY(without.xml == with.xml);

        ptxml::Element &root = *without.document->root;
        ptxml::Element *device = deviceNamed(root, "R1");
        QVERIFY(device);
        QCOMPARE(ptFittedModules(*device->child(u"ENGINE")), std::vector<QString>(4));
        QVERIFY(!ptRemovableSlots(*device->child(u"ENGINE"))[3]->child(u"MODULE"));
        QCOMPARE(lineTexts(*device->child(u"ENGINE")->child(u"RUNNINGCONFIG")).filter("Serial0/3/0"), QStringList());
        QCOMPARE(countAll(root, u"LINK"), 0);
        QCOMPARE(consistencyOf(without), QStringList());
    }
    void fittedCardsGetUniqueMacs()
    {
        Topology t;
        QVERIFY(addModel(t, "2911", "R1", 150, 150) && addModel(t, "2911", "R2", 450, 150));
        PtIds first(7);
        const PktExport scratch = exportPacketTracerFromScratch(t, 0, &m_library, &first);
        QVERIFY2(scratch.result.ok, qPrintable(scratch.result.error));
        // The document already holds the first MACs the save's generator would hand out (a single MAC,
        // or the first of a block): only reserving the document's values keeps them from coming back.
        const QString single = PtIds(11).mac();
        const QStringList taken = {single, single.left(12) + "01"};
        QString error;
        const auto edited = ptxml::parse(scratch.xml, &error);
        QVERIFY2(edited, qPrintable(error));
        int placed = 0;
        for (const PtPortRef &ref : ptPortNames(*deviceNamed(*edited, "R2")->child(u"ENGINE"))) {
            if (ref.name == "GigabitEthernet0/1" || ref.name == "GigabitEthernet0/2")
                ref.port->setChildText("MACADDRESS", taken[placed++]);
        }
        QCOMPARE(placed, 2);
        Topology opened;
        const PktImport import = importPacketTracerXml(ptxml::write(*edited), opened);
        QVERIFY2(import.result.ok, qPrintable(import.result.error));
        const QSet<QString> existing = macsOf(*import.document->root);
        QVERIFY(existing.contains(taken[0]) && existing.contains(taken[1]));
        for (const char *name : {"R1", "R2"})
            QVERIFY(opened.setModule(*deviceNamed(opened, name), 0, "HWIC-1GE-SFP").ok);
        PtIds second(11);
        const PktExport saved = exportPacketTracer(opened, *import.document, 0, &m_library, &second);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(consistencyOf(saved), QStringList());
        QSet<QString> seen;
        for (const char *name : {"R1", "R2"}) {
            const std::vector<PtPortRef> card = slotPorts(*deviceNamed(*saved.document->root, name), 0);
            QVERIFY(!card.empty());
            for (const PtPortRef &ref : card) {
                const QString mac = ref.port->textOf(u"MACADDRESS");
                QVERIFY(!mac.isEmpty());
                QVERIFY2(!existing.contains(mac), qPrintable(QString("%1 %2: %3").arg(name, ref.name, mac)));
                QVERIFY2(!seen.contains(mac), qPrintable(QString("%1 %2: %3").arg(name, ref.name, mac)));
                seen.insert(mac);
            }
        }
    }
    // A fresh wireless card starts on DHCP (as in Packet Tracer, stop 4) and is saved so: its
    // port's DHCP flag is on and the laptop opens as a DHCP client again.
    void freshWirelessCardSavesOnDhcp()
    {
        Topology t;
        Device *lap = addModel(t, "Laptop-PT", "Lap");
        QVERIFY(lap);
        QVERIFY(t.setModule(*lap, 0, "PT-LAPTOP-NM-1W").ok);
        PtIds ids(7);
        const PktExport saved = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(consistencyOf(saved), QStringList());
        bool found = false;
        for (const PtPortRef &ref : ptPortNames(*deviceNamed(*saved.document->root, "Lap")->child(u"ENGINE"))) {
            if (ref.name != "Wireless0")
                continue;
            found = true;
            QCOMPARE(ref.port->textOf(u"PORT_DHCP_ENABLE"), QString("true"));
            QCOMPARE(ref.port->textOf(u"IP"), QString());
        }
        QVERIFY(found);
        // Packet Tracer's own defaults for the card, as its Laptop-PT template holds them: SSID "Default", open.
        const ptxml::Element *common = wirelessCommonOf(saved, refOf(*deviceNamed(*saved.document->root, "Lap")), u"WIRELESS_CLIENT");
        QVERIFY(common);
        QCOMPARE(common->textOf(u"SSID"), QString("Default"));
        QCOMPARE(common->textOf(u"AUTHEN_TYPE"), QString("0"));
        const ptxml::Element *profile = deviceNamed(*saved.document->root, "Lap")->child(u"ENGINE")->child(u"WIRELESS_CLIENT")
                                            ->child(u"CURRENT_PROFILE")->child(u"WIRELESS_PROFILE");
        QCOMPARE(profile->textOf(u"SSID"), QString("Default"));
        QCOMPARE(profile->textOf(u"AUTHEN_TYPE"), QString("0"));
        Topology reopened;
        QVERIFY(importPacketTracerXml(saved.xml, reopened).result.ok);
        const auto *laptop = dynamic_cast<const Pc *>(deviceNamed(reopened, "Lap"));
        QVERIFY(laptop);
        QCOMPARE(laptop->nic().name, QString("Wireless0"));
        QCOMPARE(laptop->nic().ssid, QString("Default"));
        QVERIFY(laptop->dhcpEnabled());
        // No access point: no address, as Packet Tracer 9.0.1 shows this laptop (stop 4 re-check).
        QVERIFY(reopened.sim().runUntilIdle());
        QCOMPARE(laptop->dhcp().state(), DhcpClient::Idle);
        QVERIFY(!laptop->nic().hasAddress);
    }
    void hostCardFollows()
    {
        Topology t;
        QVERIFY(addModel(t, "Laptop-PT", "Lap"));
        PtIds ids(7);
        const PktExport scratch = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(scratch.result.ok, qPrintable(scratch.result.error));
        // What Packet Tracer holds for a DHCP client's port (missing_devices.pkt "Laptop0"), naming the wired card.
        QString error;
        const auto root = ptxml::parse(scratch.xml, &error);
        QVERIFY2(root, qPrintable(error));
        ptxml::Element *engine = deviceNamed(*root, "Lap")->child(u"ENGINE");
        engine->child(u"DHCP_CLIENT")->child(u"PORT_DATA_MAP")->append("PORT_DATA_ENTRY").append("PORT", "FastEthernet0");
        engine->child(u"DHCPV6_MAIN")->child(u"ENABLED_PORTS")->append("PORT").append("PORT_NAME", "FastEthernet0");
        Topology opened;
        const PktImport import = importPacketTracerXml(ptxml::write(*root), opened);
        QVERIFY2(import.result.ok, qPrintable(import.result.error));
        QVERIFY(opened.setModule(*deviceNamed(opened, "Lap"), 0, "PT-LAPTOP-NM-1W").ok);
        const PktExport saved = exportPacketTracer(opened, *import.document, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(consistencyOf(saved), QStringList());
        QCOMPARE(hostPortSettings(*deviceNamed(*saved.document->root, "Lap")),
                 QStringList({"DHCP_CLIENT=Wireless0", "DHCPV6_MAIN=Wireless0"}));
        Topology reopened;
        QVERIFY(importPacketTracerXml(saved.xml, reopened).result.ok);
        const auto *laptop = dynamic_cast<const Pc *>(deviceNamed(reopened, "Lap"));
        QVERIFY(laptop);
        QCOMPARE(laptop->nic().name, QString("Wireless0"));
    }
    void moduleWithoutTemplateIsLeftOut()
    {
        QVERIFY(!m_library.moduleTemplate("NM-4A/S"));
        Topology t;
        Device *router2 = addModel(t, "2811", "Router2", 150, 150);
        Device *r1 = addModel(t, "2911", "R1", 450, 150);
        QVERIFY(router2 && r1);
        int slot = -1;
        for (int i = 0; i < router2->model().slotCount(); ++i)
            if (router2->model().moduleSlots[size_t(i)].label == "1")
                slot = i;
        QVERIFY(slot >= 0);
        QVERIFY(t.setModule(*router2, slot, "NM-4A/S").ok);
        QVERIFY(t.setModule(*r1, 3, "HWIC-2T").ok);
        QVERIFY(router2->interface("Serial1/0"));
        QVERIFY(t.connect(*router2->interface("Serial1/0"), *r1->interface("Serial0/3/0")).ok);
        const QString warning = "Router2: the NM-4A/S in slot 1 and its 1 cable were left out of the saved file (the slot is "
                                "empty there): NetSim has no Packet Tracer 9.0.1 copy of this module yet.";
        PtIds ids(7);
        const PktExport first = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(first.result.ok, qPrintable(first.result.error));
        QCOMPARE(first.warnings, QStringList{warning});
        ptxml::Element &root = *first.document->root;
        ptxml::Element *device = deviceNamed(root, "Router2");
        QVERIFY(device);
        QCOMPARE(ptFittedModules(*device->child(u"ENGINE"))[size_t(slot)], QString());
        QCOMPARE(countAll(root, u"LINK"), 0);
        QCOMPARE(lineTexts(*device->child(u"ENGINE")->child(u"RUNNINGCONFIG")).filter("Serial1/"), QStringList());
        QCOMPARE(consistencyOf(first), QStringList());

        const PktExport second = exportPacketTracer(t, *first.document, 0, &m_library);
        QVERIFY2(second.result.ok, qPrintable(second.result.error));
        QCOMPARE(second.warnings, QStringList{warning});
        QCOMPARE(ptxml::diff(root, *second.document->root), QStringList());
    }
    // ---- devices added in NetSim and networks built in NetSim (design §9.1) ----
    void fromScratchSavesNewDevices()
    {
        BuiltNetwork n;
        PtIds ids(7);
        const PktExport saved = exportPacketTracerFromScratch(n.t, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(consistencyOf(saved), QStringList());
        const ptxml::Element &root = *saved.document->root;
        QCOMPARE(countAll(root, u"DEVICE"), 3); // the base's Power Distribution Device and the two
        QCOMPARE(countAll(root, u"LINK"), 1);

        Topology reopened;
        const PktImport imported = importPacketTracerXml(saved.xml, reopened);
        QVERIFY2(imported.result.ok, qPrintable(imported.result.error));
        QCOMPARE(reopened.devices().size(), size_t(2));
        QCOMPARE(reopened.links().size(), size_t(1));
        auto *router = dynamic_cast<Router *>(deviceNamed(reopened, "R1"));
        QVERIFY(router);
        QCOMPARE(router->model().id, QString("2911"));
        QCOMPARE(router->hostname, QString("R1"));
        const Interface *gi = router->interface("GigabitEthernet0/0");
        QVERIFY(gi && gi->hasAddress && gi->adminUp);
        QCOMPARE(gi->address, ip("10.0.0.1"));
        QCOMPARE(gi->prefix, 24);
        auto *pc = dynamic_cast<Pc *>(deviceNamed(reopened, "PC-A"));
        QVERIFY(pc);
        QCOMPARE(pc->nic().address, ip("10.0.0.10"));
        QCOMPARE(pc->nic().prefix, 24);
        QCOMPARE(pc->gateway, ip("10.0.0.1"));
        QCOMPARE(router->x, n.router->x);
        QCOMPARE(router->y, n.router->y);
        QCOMPARE(pc->x, n.pc->x);
        QCOMPARE(pc->y, n.pc->y);

        const ptxml::Element *r1 = deviceNamed(root, "R1");
        const QStringList lines = lineTexts(*r1->child(u"ENGINE")->child(u"RUNNINGCONFIG"));
        QVERIFY(lines.contains("hostname R1"));
        const int block = int(lines.indexOf("interface GigabitEthernet0/0"));
        QVERIFY(block >= 0);
        int end = block + 1;
        while (end < lines.size() && lines[end].startsWith(' '))
            ++end;
        QVERIFY2(lines.mid(block + 1, end - block - 1).contains(" ip address 10.0.0.1 255.255.255.0"), qPrintable(lines.join('\n')));

        // In a rack X_PN and Y_PN follow the logical position (1/4000 per unit) as Packet Tracer
        // moves them: the template's offset stays.
        const auto tpl = m_library.deviceTemplate("Router", "2911");
        QVERIFY(tpl);
        const auto offset = [](const ptxml::Element &device, QStringView pn, QStringView logical) {
            const ptxml::Element *workspace = device.child(u"WORKSPACE");
            return workspace->child(u"PHYSICAL_CPUR")->textOf(pn).toDouble() * 4000 - workspace->child(u"LOGICAL")->textOf(logical).toDouble();
        };
        QVERIFY(r1->child(u"WORKSPACE")->child(u"LOGICAL")->textOf(u"X") != tpl->device->child(u"WORKSPACE")->child(u"LOGICAL")->textOf(u"X"));
        QVERIFY(qAbs(offset(*r1, u"X_PN", u"X") - offset(*tpl->device, u"X_PN", u"X")) < 1e-6);
        QVERIFY(qAbs(offset(*r1, u"Y_PN", u"Y") - offset(*tpl->device, u"Y_PN", u"Y")) < 1e-6);
    }
    void fixedSeedIsByteIdentical()
    {
        BuiltNetwork n;
        PtIds first(7), second(7);
        const PktExport a = exportPacketTracerFromScratch(n.t, 0, &m_library, &first);
        const PktExport b = exportPacketTracerFromScratch(n.t, 0, &m_library, &second);
        QVERIFY(a.result.ok && b.result.ok);
        QVERIFY(!a.xml.isEmpty());
        QVERIFY(a.xml == b.xml);
    }
    void everyModelSurvivesAReimport()
    {
        int saved = 0;
        for (const DeviceModel &model : deviceModels()) {
            if (!model.inPtLibrary)
                continue; // left out with a warning (leavesOutWhatHasNoTemplate)
            Topology t;
            const Device *dev = addModel(t, model.id, "N1");
            PtIds ids(7);
            const PktExport out = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
            QVERIFY2(out.result.ok, qPrintable(model.id + ": " + out.result.error));
            QVERIFY2(out.warnings.isEmpty(), qPrintable(model.id + ": " + out.warnings.join("; ")));
            Topology reopened;
            QVERIFY(importPacketTracerXml(out.xml, reopened).result.ok);
            QCOMPARE(reopened.devices().size(), size_t(1));
            const Device &back = *reopened.devices().front();
            QCOMPARE(back.model().id, model.id);
            QCOMPARE(back.name, QString("N1"));
            QCOMPARE(portNamesOf(back), portNamesOf(*dev));
            ++saved;
        }
        QVERIFY2(saved >= 20, qPrintable(QString::number(saved)));
    }
    // Review Focus 4.
    void newDeviceNamesSurvive()
    {
        Topology t;
        addModel(t, "PC-PT", "Büro & Lager <1>", 150, 150);
        addModel(t, "PC-PT", "Büro & Lager <1>", 300, 150);
        addModel(t, "2911", "ISP ROUTER", 450, 150);
        PtIds ids(7);
        const PktExport saved = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(consistencyOf(saved), QStringList());
        const ptxml::Element &root = *saved.document->root;
        QStringList engineNames, nodeNames;
        for (const ptxml::Element *device : devicesOf(root)) {
            if (device->child(u"ENGINE")->textOf(u"TYPE") == "Power Distribution Device")
                continue;
            engineNames << device->child(u"ENGINE")->textOf(u"NAME");
            nodeNames << physicalNode(root, *device)->textOf(u"NAME");
        }
        const QStringList expected = {"Büro & Lager <1>", "Büro & Lager <1>", "ISP ROUTER"};
        engineNames.sort();
        nodeNames.sort();
        QCOMPARE(engineNames, expected);
        QCOMPARE(nodeNames, expected);
        Topology reopened;
        QVERIFY(importPacketTracerXml(saved.xml, reopened).result.ok);
        QStringList reopenedNames;
        for (const auto &dev : reopened.devices())
            reopenedNames << dev->name;
        reopenedNames.sort();
        QCOMPARE(reopenedNames, expected);
    }
    void leavesOutWhatHasNoTemplate_data()
    {
        QTest::addColumn<int>("cables");
        QTest::addColumn<QString>("warning");
        const QString why = " left out of the saved file: NetSim has no Packet Tracer 9.0.1 template for this model yet.";
        QTest::newRow("no cable") << 0 << kSwitch3Warning;
        QTest::newRow("1 cable") << 1 << "Switch3 (IE-9320-26S2C) and its 1 cable were" + why;
        QTest::newRow("2 cables") << 2 << "Switch3 (IE-9320-26S2C) and its 2 cables were" + why;
    }
    void leavesOutWhatHasNoTemplate()
    {
        QFETCH(int, cables);
        QFETCH(QString, warning);
        QVERIFY(!m_library.deviceTemplate("MultiLayerSwitch", "IE-9320-26S2C"));
        Topology t;
        Device *sw = addModel(t, "IE-9320-26S2C", "Switch3");
        QVERIFY(sw);
        for (int i = 0; i < cables; ++i) {
            auto *pc = static_cast<Pc *>(addModel(t, "PC-PT", QString("PC%1").arg(i)));
            QVERIFY(t.connect(pc->nic(), *sw->firstFreeInterface()).ok);
        }
        PtIds ids(7);
        const PktExport saved = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList{warning});
        QCOMPARE(countAll(*saved.document->root, u"DEVICE"), 1 + cables);
        QCOMPARE(countAll(*saved.document->root, u"LINK"), 0);
        QCOMPARE(consistencyOf(saved), QStringList());
    }
    void leavesOutPlaceholdersFromScratch()
    {
        Topology t;
        PlaceholderDevice *cloud = t.addPlaceholder("Cloud", "Cloud-PT");
        cloud->name = "Cloud0";
        cloud->addPort("Ethernet6", "eCopperFastEthernet");
        auto *pc = static_cast<Pc *>(addModel(t, "PC-PT", "PC0"));
        QVERIFY(t.connectPlaceholder(*cloud->interface("Ethernet6"), pc->nic(), "eCopper", "eStraightThrough").ok);
        PtIds ids(7);
        const PktExport saved = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList{"Cloud0 (Cloud-PT) and its cables were left out of the saved file: NetSim cannot "
                                             "create this device in Packet Tracer files yet."});
        QCOMPARE(countAll(*saved.document->root, u"DEVICE"), 2);
        QCOMPARE(countAll(*saved.document->root, u"LINK"), 0);
    }
    // ---- adding a component later needs no code change (design §13) ----
    void addingAModuleLaterNeedsNoCode()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(copyLibraryWithout(dir.path(), "1841.pkt"));
        Topology t;
        Device *r1 = addModel(t, "1841", "R1");
        QVERIFY(r1);
        QVERIFY(t.setModule(*r1, 0, "WIC-2T").ok);

        PtTemplateLibrary without({dir.path()});
        PtIds firstIds(9);
        const PktExport first = exportPacketTracerFromScratch(t, 0, &without, &firstIds);
        QVERIFY2(first.result.ok, qPrintable(first.result.error));
        QCOMPARE(first.warnings, QStringList{"R1: the WIC-2T in slot 0/0 was left out of the saved file (the slot is empty "
                                             "there): NetSim has no Packet Tracer 9.0.1 copy of this module yet."});
        ptxml::Element *before = deviceNamed(*first.document->root, "R1");
        QVERIFY(before);
        QCOMPARE(ptFittedModules(*before->child(u"ENGINE"))[0], QString());
        QCOMPARE(consistencyOf(first), QStringList());

        QVERIFY(QFile::copy(libraryFolder() + "/1841.pkt", dir.filePath("1841.pkt")));
        PtTemplateLibrary with({dir.path()});
        PtIds secondIds(9);
        const PktExport second = exportPacketTracerFromScratch(t, 0, &with, &secondIds);
        QVERIFY2(second.result.ok, qPrintable(second.result.error));
        QCOMPARE(second.warnings, QStringList());
        ptxml::Element *after = deviceNamed(*second.document->root, "R1");
        QVERIFY(after);
        QCOMPARE(ptFittedModules(*after->child(u"ENGINE"))[0], QString("WIC-2T"));
        QCOMPARE(consistencyOf(second), QStringList());

        // Every difference lies in slot 0 or in the card's Serial0/0/* blocks of the running config.
        const QString slotPath = ptRemovableSlots(*after->child(u"ENGINE"))[0]->path();
        const ptxml::Element *config = after->child(u"ENGINE")->child(u"RUNNINGCONFIG");
        const QStringList lines = ptxml::diff(*first.document->root, *second.document->root);
        QVERIFY(!lines.isEmpty());
        int addedLines = 0;
        for (const QString &line : lines) {
            if (line == config->path() + ": added LINE")
                ++addedLines;
            else
                QVERIFY2(line.startsWith(slotPath + ":") || line.startsWith(slotPath + "/"), qPrintable(line));
        }
        QStringList kept, serial;
        bool inSerial = false;
        for (const QString &line : lineTexts(*config)) {
            if (line.startsWith("interface "))
                inSerial = line.startsWith("interface Serial0/0/");
            (inSerial ? serial : kept) << line;
            if (line == "!")
                inSerial = false;
        }
        QVERIFY(serial.contains("interface Serial0/0/0") && serial.contains("interface Serial0/0/1"));
        QCOMPARE(addedLines, int(serial.size()));
        QCOMPARE(kept, lineTexts(*before->child(u"ENGINE")->child(u"RUNNINGCONFIG")));
    }
    void addingAModelLaterNeedsNoCode()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(copyLibraryWithout(dir.path(), "missing_devices.pkt"));
        Topology t;
        QVERIFY(addModel(t, "3650-24PS", "MLS1"));

        PtTemplateLibrary without({dir.path()});
        PtIds firstIds(9);
        const PktExport first = exportPacketTracerFromScratch(t, 0, &without, &firstIds);
        QVERIFY2(first.result.ok, qPrintable(first.result.error));
        QCOMPARE(first.warnings, QStringList{"MLS1 (3650-24PS) was left out of the saved file: NetSim has no Packet Tracer "
                                             "9.0.1 template for this model yet."});
        QVERIFY(!deviceNamed(*first.document->root, "MLS1"));
        QCOMPARE(consistencyOf(first), QStringList());

        QVERIFY(QFile::copy(libraryFolder() + "/missing_devices.pkt", dir.filePath("missing_devices.pkt")));
        PtTemplateLibrary with({dir.path()});
        PtIds secondIds(9);
        const PktExport second = exportPacketTracerFromScratch(t, 0, &with, &secondIds);
        QVERIFY2(second.result.ok, qPrintable(second.result.error));
        QCOMPARE(second.warnings, QStringList());
        ptxml::Element *saved = deviceNamed(*second.document->root, "MLS1");
        QVERIFY(saved);
        QCOMPARE(saved->child(u"ENGINE")->child(u"TYPE")->attribute(u"model"), QString("3650-24PS"));
        QCOMPARE(consistencyOf(second), QStringList());
    }
    // Review Focus 2.
    void secondSaveIsIncremental()
    {
        BuiltNetwork n;
        addModel(n.t, "IE-9320-26S2C", "Switch3");
        PtIds ids(7);
        const PktExport first = exportPacketTracerFromScratch(n.t, 0, &m_library, &ids);
        QVERIFY2(first.result.ok, qPrintable(first.result.error));
        QCOMPARE(first.warnings, QStringList{kSwitch3Warning});
        const PktExport second = exportPacketTracer(n.t, *first.document, 0, &m_library);
        QVERIFY2(second.result.ok, qPrintable(second.result.error));
        QCOMPARE(second.warnings, QStringList{kSwitch3Warning});
        QString error;
        const auto a = ptxml::parse(first.xml, &error);
        const auto b = ptxml::parse(second.xml, &error);
        QVERIFY(a && b);
        QCOMPARE(ptxml::diff(*a, *b), QStringList());
        QCOMPARE(countAll(*b, u"DEVICE"), countAll(*a, u"DEVICE"));
    }
    void missingLibrary()
    {
        PtTemplateLibrary lib({"/nonexistent"});
        BuiltNetwork n;
        const PktExport scratch = exportPacketTracerFromScratch(n.t, 0, &lib);
        QVERIFY(!scratch.result.ok);
        QCOMPARE(scratch.result.error, QString("NetSim's blank Packet Tracer document is missing, so this network cannot be "
                                               "saved. Reinstalling NetSim restores it."));
        QVERIFY(scratch.xml.isEmpty());

        Opened o;
        addModel(o.t, "PC-PT", "PC9", 10, 10);
        const PktExport saved = exportPacketTracer(o.t, *o.import.document, 0, &lib);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList({"PC9 (PC-PT) was left out of the saved file: NetSim has no Packet Tracer 9.0.1 "
                                              "template for this model yet.",
                                              "NetSim's device templates are missing (looked in "
                                                  + QDir::toNativeSeparators("/nonexistent")
                                                  + "); reinstalling NetSim restores them."}));
    }
    void unchangedSaveDoesNotLoadTheLibrary()
    {
        PtTemplateLibrary lib({libraryFolder()});
        Opened o;
        o.pc0->name = "Desk";
        const PktExport saved = exportPacketTracer(o.t, *o.import.document, 0, &lib);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QVERIFY(!lib.loaded());
    }
    void refusesAnInconsistentResult()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QVERIFY(QFile::copy(libraryFolder() + "/base.pkt", dir.filePath("base.pkt")));
        QFile source(libraryFolder() + "/End Devices.pkt");
        QVERIFY(source.open(QIODevice::ReadOnly));
        QByteArray xml;
        QVERIFY(decodePktFile(source.readAll(), &xml).ok);
        QString error;
        const auto root = ptxml::parse(xml, &error);
        QVERIFY(root);
        ptxml::Element *pc0 = deviceNamed(*root, "PC0");
        QVERIFY(pc0);
        ptxml::Element *map = pc0->child(u"ENGINE")->child(u"DHCP_CLIENT")->child(u"PORT_DATA_MAP");
        QVERIFY(map);
        map->append("PORT_DATA_ENTRY").append("PORT", "Bogus0");
        QFile damaged(dir.filePath("End Devices.pkt"));
        QVERIFY(damaged.open(QIODevice::WriteOnly));
        QVERIFY(damaged.write(encodePktFile(ptxml::write(*root))) > 0);
        damaged.close();

        PtTemplateLibrary lib({dir.path()});
        Topology t;
        addModel(t, "PC-PT", "PC-A");
        PtIds ids(7);
        const PktExport saved = exportPacketTracerFromScratch(t, 0, &lib, &ids);
        QVERIFY(!saved.result.ok);
        QCOMPARE(saved.result.error, QString("NetSim could not build a valid Packet Tracer file (PC-A's DHCP settings name a "
                                             "port it does not have). Nothing was saved. Please report this."));
        QVERIFY(saved.xml.isEmpty());
    }
    void existingProblemsDoNotBlock()
    {
        Opened o; // every device of the fixture has the same memory address; PC1's cluster is missing
        const QStringList existing = ptConsistencyProblems(*o.original);
        QVERIFY(existing.contains("two devices share the memory address 4237498880"));
        QVERIFY(existing.contains("PC1 is in a cluster that does not exist"));
        const PktExport saved = exportPacketTracer(o.t, *o.import.document, 0, &m_library);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(ptxml::diff(*o.original, *saved.document->root), QStringList());
        // Renamed, the device still has the problem it had, under its new name.
        o.pc1->name = "Desk 1";
        const PktExport renamed = exportPacketTracer(o.t, *o.import.document, 0, &m_library);
        QVERIFY2(renamed.result.ok, qPrintable(renamed.result.error));
        QVERIFY(consistencyOf(renamed).contains("Desk 1 is in a cluster that does not exist"));
    }
    // ---- new devices and cables in opened files (Task 10) ----
    void addingADeviceChangesOnlyItsElements()
    {
        Reopened o(m_library);
        QVERIFY2(o.import.result.ok, qPrintable(o.import.result.error));
        Device *r1 = deviceNamed(o.t, "R1");
        QVERIFY(r1);
        Device *s1 = addModel(o.t, "2960-24TT", "S1", 600, 150);
        QVERIFY(s1);
        QVERIFY(o.t.connect(*r1->interface("GigabitEthernet0/1"), *s1->interface("GigabitEthernet0/1")).ok);
        PtIds ids(11);
        const PktExport saved = exportPacketTracer(o.t, *o.import.document, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QString error;
        const auto written = ptxml::parse(saved.xml, &error);
        QVERIFY2(written, qPrintable(error));
        const QStringList diff = ptxml::diff(*o.original, *written);
        QCOMPARE(diff.size(), 3);
        QCOMPARE(diff.filter(QRegularExpression(": added DEVICE$")).size(), 1);
        QCOMPARE(diff.filter(QRegularExpression(": added NODE$")).size(), 1);
        QCOMPARE(diff.filter(QRegularExpression(": added LINK$")).size(), 1);
        QCOMPARE(consistencyOf(saved), QStringList());
    }
    void cablesBetweenNewDevices()
    {
        Topology t;
        auto *pc = static_cast<Pc *>(addModel(t, "PC-PT", "PC-A", 150, 300));
        Device *s1 = addModel(t, "2960-24TT", "S1", 300, 300);
        Device *r1 = addModel(t, "2911", "R1", 450, 150);
        QVERIFY(pc && s1 && r1);
        QVERIFY(t.connect(pc->nic(), *s1->interface("FastEthernet0/1")).ok);
        QVERIFY(t.connect(*s1->interface("GigabitEthernet0/1"), *r1->interface("GigabitEthernet0/0")).ok);
        PtIds ids(7);
        const PktExport saved = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(consistencyOf(saved), QStringList());
        const ptxml::Element &root = *saved.document->root;
        const auto links = root.child(u"NETWORK")->child(u"LINKS")->all(u"LINK");
        QCOMPARE(links.size(), size_t(2));
        const ptxml::Element *pcDevice = deviceNamed(root, "PC-A");
        const ptxml::Element *s1Device = deviceNamed(root, "S1");
        const ptxml::Element *r1Device = deviceNamed(root, "R1");
        QVERIFY(pcDevice && s1Device && r1Device);
        QCOMPARE(saved.document->deviceRef.value(s1->id()), refOf(*s1Device));
        const auto checkEnds = [](const ptxml::Element &link, const ptxml::Element &from, const QString &fromPort,
                                  const ptxml::Element &to, const QString &toPort) {
            const ptxml::Element *cable = link.child(u"CABLE");
            const auto ports = cable->all(u"PORT");
            return cable->textOf(u"FROM") == refOf(from) && cable->textOf(u"TO") == refOf(to) && ports.size() == 2
                && ports[0]->text == fromPort && ports[1]->text == toPort
                && cable->textOf(u"FROM_DEVICE_MEM_ADDR") == devAddrOf(from) && cable->textOf(u"TO_DEVICE_MEM_ADDR") == devAddrOf(to)
                && !devAddrOf(from).isEmpty() && !devAddrOf(to).isEmpty();
        };
        QVERIFY2(checkEnds(*links[0], *pcDevice, pc->nic().name, *s1Device, "FastEthernet0/1"), qPrintable(cableFields(*links[0]).join(' ')));
        QVERIFY2(checkEnds(*links[1], *s1Device, "GigabitEthernet0/1", *r1Device, "GigabitEthernet0/0"),
                 qPrintable(cableFields(*links[1]).join(' ')));

        Topology reopened;
        const PktImport imported = importPacketTracerXml(saved.xml, reopened);
        QVERIFY2(imported.result.ok, qPrintable(imported.result.error));
        QCOMPARE(cablesOf(reopened), cablesOf(t));
    }
    // Review Focus 1: the 2911 template is named "Router6"; an opened file has its own "Router6".
    void newDeviceLeavesOtherContextsAlone()
    {
        Reopened o(m_library, [](ptxml::Element &root) {
            ptxml::Element *r1 = deviceNamed(root, "R1");
            r1->child(u"ENGINE")->child(u"NAME")->text = "Router6";
            nodeNamed(root, uuidOf(*r1))->child(u"NAME")->text = "Router6";
            ptxml::Element *manager = root.child(u"EXT_PORT_MGR");
            if (!manager)
                manager = &root.append("EXT_PORT_MGR");
            ptxml::Element &context = manager->append("CONTEXT");
            context.append("PORT_TYPE", "NETCON");
            context.append("DEV_NAME", "Router6");
            context.append("PORT", "58000");
            context.append("ENABLED", "NO");
        });
        QVERIFY2(o.import.result.ok, qPrintable(o.import.result.error));
        QVERIFY(deviceNamed(o.t, "Router6"));
        QCOMPARE(m_library.deviceTemplate("Router", "2911")->device->child(u"ENGINE")->textOf(u"NAME"), QString("Router6"));
        addModel(o.t, "2911", "R9", 600, 150);
        PtIds ids(11);
        const PktExport saved = exportPacketTracer(o.t, *o.import.document, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QStringList contexts;
        for (const ptxml::Element *context : saved.document->root->child(u"EXT_PORT_MGR")->all(u"CONTEXT"))
            contexts << context->textOf(u"DEV_NAME");
        QCOMPARE(contexts, QStringList{"Router6"});
        QVERIFY(deviceNamed(*saved.document->root, "Router6"));
        QVERIFY(deviceNamed(*saved.document->root, "R9"));
        QCOMPARE(consistencyOf(saved), QStringList());
    }
    // Review Focus 3.
    void deletingASavedNewDeviceLeavesNoTrace()
    {
        Topology t;
        auto *pc1 = static_cast<Pc *>(addModel(t, "PC-PT", "PC-A", 150, 300));
        auto *pc2 = static_cast<Pc *>(addModel(t, "PC-PT", "PC-B", 300, 300));
        Device *s1 = addModel(t, "2960-24TT", "S1", 225, 150);
        QVERIFY(pc1 && pc2 && s1);
        QVERIFY(t.connect(pc1->nic(), *s1->interface("FastEthernet0/1")).ok);
        QVERIFY(t.connect(pc2->nic(), *s1->interface("FastEthernet0/2")).ok);
        PtIds ids(7);
        const PktExport first = exportPacketTracerFromScratch(t, 0, &m_library, &ids);
        QVERIFY2(first.result.ok, qPrintable(first.result.error));
        const ptxml::Element *switchDevice = deviceNamed(*first.document->root, "S1");
        QVERIFY(switchDevice);
        const QString ref = refOf(*switchDevice), uuid = uuidOf(*switchDevice);
        QVERIFY(!ref.isEmpty() && !uuid.isEmpty());
        QCOMPARE(countAll(*first.document->root, u"LINK"), 2);

        t.removeDevice(s1->id());
        const PktExport second = exportPacketTracer(t, *first.document, 0, &m_library);
        QVERIFY2(second.result.ok, qPrintable(second.result.error));
        QCOMPARE(second.warnings, QStringList());
        const ptxml::Element &root = *second.document->root;
        QCOMPARE(mentions(root, ref, {}), QStringList());
        QCOMPARE(mentions(root, uuid, uuid), QStringList());
        QCOMPARE(countAll(root, u"LINK"), 0);
        QCOMPARE(countAll(root, u"DEVICE"), countAll(*first.document->root, u"DEVICE") - 1);
        QCOMPARE(consistencyOf(second), QStringList());
        const PktExport third = exportPacketTracer(t, *second.document, 0, &m_library);
        QVERIFY2(third.result.ok, qPrintable(third.result.error));
        QCOMPARE(ptxml::diff(root, *third.document->root), QStringList());
    }
    // A module NetSim does not simulate leaves its slot empty in NetSim: as imported, that is no
    // change, so its ports and their cables stay.
    void unsimulatedModulesAreNoChange()
    {
        Opened o(cabledHwic4esw());
        QVERIFY(o.router);
        QCOMPARE(o.router->moduleInSlot(1), QString());
        QCOMPARE(o.router->unsimulatedModule(1), QString("HWIC-4ESW"));
        QCOMPARE(o.router->unsimulatedModule(0), QString());
        Interface *esw = o.router->interface("FastEthernet0/1/0");
        QVERIFY(esw);
        QVERIFY(esw->media == PortMedia::Other);
        QVERIFY(esw->link);
        PktExport saved;
        QCOMPARE(o.save(&saved), QStringList());
        QVERIFY(saved.result.ok);
        QCOMPARE(countAll(*saved.document->root, u"LINK"), countAll(*o.original, u"LINK"));
    }
    // Design §7: emptying a slot that holds a module NetSim does not simulate removes the module and
    // its cables from the file, as Packet Tracer does; it never loads the library.
    void emptyingAnUnsimulatedSlot()
    {
        Opened o(cabledHwic4esw());
        QVERIFY(o.router);
        PktExport unedited;
        QCOMPARE(o.save(&unedited), QStringList());
        const QStringList problemsBefore = consistencyOf(unedited);
        const int links = countAll(*o.original, u"LINK");
        QCOMPARE(cablesNaming(*o.original, "FastEthernet0/1/0"), 1);

        QVERIFY(o.t.setModule(*o.router, 1, QString()).ok);
        QVERIFY(!o.router->interface("FastEthernet0/1/0"));
        const PktExport without = exportPacketTracer(o.t, *o.import.document, 0, nullptr);
        QVERIFY2(without.result.ok, qPrintable(without.result.error));
        QCOMPARE(without.warnings, QStringList());
        ptxml::Element &root = *without.document->root;
        const ptxml::Element *router = deviceElement(without, "r");
        QVERIFY(router);
        QVERIFY(!ptRemovableSlots(*router->child(u"ENGINE"))[1]->child(u"MODULE"));
        QCOMPARE(cablesNaming(root, "FastEthernet0/1/0"), 0);
        QCOMPARE(countAll(root, u"LINK"), links - 1);
        for (const QString &problem : consistencyOf(without))
            QVERIFY2(problemsBefore.contains(problem), qPrintable(problem));

        PtTemplateLibrary lib({libraryFolder()});
        const PktExport with = exportPacketTracer(o.t, *o.import.document, 0, &lib);
        QVERIFY2(with.result.ok, qPrintable(with.result.error));
        QVERIFY(with.xml == without.xml);
        QVERIFY(!lib.loaded());
    }
    // Design §7: a slot with a simulated module and a kept port NetSim does not simulate can be changed.
    void simulatedModuleWithKeptOtherPort()
    {
        Opened o;
        QVERIFY(o.router);
        QCOMPARE(o.router->moduleInSlot(0), QString("WIC-2T"));
        o.router->addOtherPort("Console0/0/9", "eSerial", 0);
        QVERIFY(o.t.setModule(*o.router, 0, "WIC-2T").ok); // the module it holds: nothing changes
        QVERIFY(o.router->interface("Console0/0/9"));
        const Result fitted = o.t.setModule(*o.router, 0, "WIC-1T");
        QVERIFY2(fitted.ok, qPrintable(fitted.error));
        QCOMPARE(o.router->moduleInSlot(0), QString("WIC-1T"));
        PtIds ids(7);
        const PktExport saved = exportPacketTracer(o.t, *o.import.document, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(ptFittedModules(*deviceElement(saved, "r")->child(u"ENGINE"))[0], QString("WIC-1T"));
    }
    void warnsAboutAnnotations()
    {
        Opened o;
        QCOMPARE(exportPacketTracer(o.t, *o.import.document).warnings, QStringList());
        const PktExport saved = exportPacketTracer(o.t, *o.import.document, 2);
        QVERIFY(saved.result.ok);
        QCOMPARE(saved.warnings, QStringList({"2 boxes and text notes are not saved in Packet Tracer files yet; they will be "
                                               "missing when the file is opened again."}));
        QCOMPARE(exportPacketTracer(o.t, *o.import.document, 1).warnings,
                 QStringList({"1 box or text note is not saved in Packet Tracer files yet; it will be missing when the "
                              "file is opened again."}));
    }
    // Optional: PKT_SAMPLES_DIR holds decoded Packet Tracer XML files. Saving each version 9
    // file unedited changes nothing.
    void idempotentOnSamples()
    {
        const QString dir = qEnvironmentVariable("PKT_SAMPLES_DIR");
        if (dir.isEmpty())
            QSKIP("set PKT_SAMPLES_DIR to a directory of decoded Packet Tracer XML files");
        const QStringList files = importableSamples(dir);
        QVERIFY2(!files.isEmpty(), qPrintable("no importable *.xml in " + dir));
        QStringList failures;
        for (const QString &name : files) {
            QByteArray data;
            QVERIFY(readAll(QDir(dir).filePath(name), &data));
            const QStringList diff = idempotenceDiff(data);
            if (!diff.isEmpty())
                failures << name + ": " + diff.mid(0, 3).join(" | ");
        }
        qInfo() << "files" << files.size() << "failing" << failures.size();
        QVERIFY2(failures.isEmpty(), qPrintable(failures.mid(0, 5).join("\n")));
    }
    // Optional, with PKT_SAMPLES_DIR: an edited save re-imports with the edits and keeps every
    // other device and cable.
    void roundTripOnSamples()
    {
        const QString dir = qEnvironmentVariable("PKT_SAMPLES_DIR");
        if (dir.isEmpty())
            QSKIP("set PKT_SAMPLES_DIR to a directory of decoded Packet Tracer XML files");
        const QStringList files = importableSamples(dir);
        QVERIFY2(!files.isEmpty(), qPrintable("no importable *.xml in " + dir));
        QStringList failures;
        for (const QString &name : files) {
            QByteArray data;
            QVERIFY(readAll(QDir(dir).filePath(name), &data));
            const QStringList problems = roundTrip(data, nullptr);
            if (!problems.isEmpty())
                failures << name + ": " + problems.join("; ");
        }
        qInfo() << "files" << files.size() << "failing" << failures.size();
        QVERIFY2(failures.isEmpty(), qPrintable(failures.mid(0, 5).join("\n")));
    }
    // Optional: PKT_SAMPLE names a user's file (.pkt or decoded XML): both checks on it.
    void userFile()
    {
        const QByteArray path = qgetenv("PKT_SAMPLE");
        if (path.isEmpty())
            QSKIP("PKT_SAMPLE not set");
        QByteArray data;
        QVERIFY(readAll(QString::fromLocal8Bit(path), &data));
        const QStringList diff = idempotenceDiff(data);
        for (const QString &line : diff.mid(0, 20))
            qInfo().noquote() << " " << line;
        QCOMPARE(diff, QStringList());
        RoundTripEdits e;
        const QStringList problems = roundTrip(data, &e);
        qInfo().noquote() << "renamed" << e.renamed << "->" << e.newName << "| moved to" << e.x << e.y << "|" << e.addressed << e.port
                          << "->" << e.address << "| removed cable" << e.removedCable;
        QCOMPARE(problems, QStringList());
    }
    // Developer: PKT_ROUND1_OUT (a directory), PKT_REFERENCE and PKT_AB11 (the user's .pkt files)
    // write the round-1 files for Packet Tracer and README.txt listing their edits.
    void prepareRoundOne()
    {
        const QString out = qEnvironmentVariable("PKT_ROUND1_OUT");
        const QString reference = qEnvironmentVariable("PKT_REFERENCE"), ab11 = qEnvironmentVariable("PKT_AB11");
        if (out.isEmpty() || reference.isEmpty() || ab11.isEmpty())
            QSKIP("set PKT_ROUND1_OUT, PKT_REFERENCE and PKT_AB11");
        QStringList none, edits;
        QCOMPARE(writeRoundOneFile(reference, QDir(out).filePath("reference-netsim.pkt"),
                                   [](Topology &, const PktDocument &) { return QStringList(); }, &none),
                 QString());
        const auto edit = [](Topology &t, const PktDocument &doc) {
            QStringList d;
            const auto inDocument = [&](const Device *x) { return doc.device(doc.deviceRef.value(x->id())) != nullptr; };
            const auto isSwitch = [](const Device *x) { return x->kind() == DeviceKind::Switch || x->kind() == DeviceKind::MultilayerSwitch; };
            QSet<int> usedLinks, usedDevices, cabled;
            // 1. a PC renamed and moved
            for (const auto &x : t.devices()) {
                if (x->kind() != DeviceKind::Pc || !inDocument(x.get()))
                    continue;
                d << QString("PC \"%1\": renamed to \"Büro PC\"; moved from (%2, %3) to (%4, %5) in Packet Tracer's logical view")
                         .arg(x->name, pkt(x->x), pkt(x->y), pkt(x->x + 90), pkt(x->y + 60));
                x->name = "Büro PC";
                x->x += 90;
                x->y += 60;
                usedDevices.insert(x->id());
                break;
            }
            // 2. a router interface readdressed, on a router with lines NetSim keeps verbatim
            Router *chosen = nullptr;
            Interface *iface = nullptr;
            for (int pass = 0; pass < 2 && !iface; ++pass) {
                for (const auto &x : t.devices()) {
                    auto *router = dynamic_cast<Router *>(x.get());
                    if (iface || !router || !inDocument(router) || (pass == 0 && router->extraConfig.isEmpty()))
                        continue;
                    for (const auto &candidate : router->interfaces()) {
                        if (!iface && !candidate->isVirtual() && candidate->hasAddress && candidate->network().prefix() <= 29) {
                            chosen = router;
                            iface = candidate.get();
                        }
                    }
                }
            }
            if (iface) {
                const Ipv4Network net = iface->network();
                const Ipv4Address last(net.broadcast().value() - 1), first(net.address().value() + 1);
                const Ipv4Address moved = iface->address == last ? first : last;
                d << QString("Router \"%1\" (%2 lines NetSim keeps verbatim): %3 address %4/%5 -> %6/%5")
                         .arg(chosen->name).arg(chosen->extraConfig.size()).arg(iface->name, iface->address.toString()).arg(net.prefix()).arg(moved.toString());
                chosen->setInterfaceAddress(*iface, moved, net.prefix());
                usedDevices.insert(chosen->id());
            }
            // 3. one cable's type changed, 4. another removed (cables of the first PC are left alone)
            Link *retyped = nullptr, *removed = nullptr;
            for (const auto &l : t.links()) {
                const bool copper = l->type == CableType::CopperStraight || l->type == CableType::CopperCross;
                if (!doc.linkKey.contains(l->id) || usedDevices.contains(l->a->device->id()) || usedDevices.contains(l->b->device->id()))
                    continue;
                if (copper && !retyped)
                    retyped = l.get();
                else if (copper && !removed && l.get() != retyped)
                    removed = l.get();
            }
            const auto ends = [](const Link *l) {
                return QString("%1 %2 - %3 %4").arg(l->a->device->name, l->a->name, l->b->device->name, l->b->name);
            };
            if (retyped) {
                const CableType now = retyped->type == CableType::CopperStraight ? CableType::CopperCross : CableType::CopperStraight;
                d << QString("Cable %1: %2 -> %3 (Packet Tracer shows the link red when the type is wrong for the two ports)")
                         .arg(ends(retyped), cableTypeDisplayName(retyped->type), cableTypeDisplayName(now));
                t.setLinkCable(retyped->id, now);
                usedLinks.insert(retyped->id);
                cabled << retyped->a->device->id() << retyped->b->device->id();
            }
            if (removed) {
                d << "Cable removed: " + ends(removed);
                usedLinks.insert(removed->id);
                cabled << removed->a->device->id() << removed->b->device->id();
                t.removeLink(removed->id);
            }
            // 5. one switch deleted (not at a cable above)
            Device *doomed = nullptr;
            for (const auto &x : t.devices()) {
                const bool touched = cabled.contains(x->id());
                if (!doomed && isSwitch(x.get()) && inDocument(x.get()) && !touched)
                    doomed = x.get();
            }
            if (doomed) {
                QStringList cables;
                for (const auto &p : doomed->interfaces()) {
                    if (p->link)
                        cables << QString("%1 - %2 %3").arg(p->name, p->peer()->device->name, p->peer()->name);
                }
                d << QString("Switch deleted: \"%1\" with its cables (%2)").arg(doomed->name, cables.join("; "));
                t.removeDevice(doomed->id());
            }
            return d;
        };
        QCOMPARE(writeRoundOneFile(ab11, QDir(out).filePath("ab11-netsim.pkt"), edit, &edits), QString());
        QFile readme(QDir(out).filePath("README.txt"));
        QVERIFY(readme.open(QIODevice::WriteOnly));
        readme.write("Packet Tracer round 1 -- written by NetSim's own save path\n\n"
                     "reference-netsim.pkt\n  reference.pkt opened in NetSim and saved without any edit.\n\n"
                     "ab11-netsim.pkt\n  AB11 Routing.pkt with these edits (and no others):\n");
        for (const QString &line : edits)
            readme.write("  - " + line.toUtf8() + "\n");
        readme.write("\nPositions are Packet Tracer's logical-view coordinates.\n");
        QVERIFY(edits.size() >= 5);
    }
    // Developer: PKT_ROUND2_OUT (a directory) and PKT_AB11 write the round-2 file for Packet Tracer
    // (VLANs, a trunk, router-on-a-stick subinterfaces, a DHCP pool, a computer on DHCP) and its
    // README.txt. Wireless is not part of it: it needs a version 9 file with an access point.
    void prepareRoundTwo()
    {
        const QString out = qEnvironmentVariable("PKT_ROUND2_OUT"), ab11 = qEnvironmentVariable("PKT_AB11");
        if (out.isEmpty() || ab11.isEmpty())
            QSKIP("set PKT_ROUND2_OUT and PKT_AB11");
        QStringList edits;
        const auto edit = [](Topology &t, const PktDocument &doc) {
            QStringList d;
            const auto inDocument = [&](const Device *x) { return doc.device(doc.deviceRef.value(x->id())) != nullptr; };
            // A 2950 with a port cabled to a 1841 and the most PCs on other ports.
            Switch *sw = nullptr;
            Router *router = nullptr;
            Interface *trunk = nullptr, *parent = nullptr;
            QList<Interface *> pcPorts;
            for (const auto &x : t.devices()) {
                auto *candidate = dynamic_cast<Switch *>(x.get());
                if (!candidate || candidate->isLayer3() || !inDocument(candidate) || candidate->model().id != "2950-24")
                    continue;
                Interface *up = nullptr, *far = nullptr;
                QList<Interface *> pcs;
                for (const auto &p : candidate->interfaces()) {
                    Interface *peer = p->link ? p->peer() : nullptr;
                    if (!peer || p->isVirtual())
                        continue;
                    if (!up && peer->device->kind() == DeviceKind::Router && peer->device->model().id == "1841" && inDocument(peer->device)) {
                        up = p.get();
                        far = peer;
                    } else if (peer->device->kind() == DeviceKind::Pc && inDocument(peer->device)) {
                        pcs << p.get();
                    }
                }
                if (up && !pcs.isEmpty() && pcs.size() > pcPorts.size()) {
                    sw = candidate;
                    trunk = up;
                    parent = far;
                    router = static_cast<Router *>(far->device);
                    pcPorts = pcs;
                }
            }
            if (!sw)
                return QStringList{"no 2950 with a 1841 and a PC in the file"};
            // The file's switches have one PC each: a second PC is cabled to a free port of this one.
            QStringList moved;
            if (pcPorts.size() < 2) {
                Pc *other = nullptr;
                for (const auto &x : t.devices()) {
                    auto *pc = dynamic_cast<Pc *>(x.get());
                    if (!other && pc && inDocument(pc) && pc->nic().link && pc->nic().peer()->device != sw
                        && pc->nic().peer()->device->kind() == DeviceKind::Switch && pc != pcPorts[0]->peer()->device)
                        other = pc;
                }
                Interface *free = nullptr;
                for (const auto &p : sw->interfaces()) {
                    if (!free && !p->link && !p->isVirtual() && p->name.startsWith("FastEthernet"))
                        free = p.get();
                }
                if (!other || !free)
                    return QStringList{"no second PC or free port for the second VLAN"};
                const Interface *oldPeer = other->nic().peer();
                moved << QString("PC \"%1\": cable moved from %2 %3 to %4 %5 (cable removed, new straight-through cable added)")
                             .arg(other->name, oldPeer->device->name, oldPeer->name, sw->name, free->name);
                t.removeLink(other->nic().link->id);
                if (!t.connect(other->nic(), *free).ok)
                    return QStringList{"cannot cable the second PC"};
                pcPorts << free;
            }
            const auto mode = [](const Interface &p) {
                return p.mode == SwitchportMode::Trunk ? QString("trunk") : QString("access VLAN %1").arg(p.accessVlan);
            };
            Interface *sales = pcPorts[0], *staff = pcPorts[1];
            Pc *salesPc = static_cast<Pc *>(sales->peer()->device);
            Pc *staffPc = static_cast<Pc *>(staff->peer()->device);
            const QString oldSales = mode(*sales), oldStaff = mode(*staff), oldTrunk = mode(*trunk);
            d << QString("Switch \"%1\" (2950-24): VLAN 10 \"Sales\" and VLAN 20 \"Staff\" created").arg(sw->name);
            sw->createVlan(10, "Sales");
            sw->createVlan(20, "Staff");
            sw->setAccessVlan(*sales, 10);
            sw->setAccessVlan(*staff, 20);
            d << QString("  %1 (to PC \"%2\"): %3 -> access VLAN 10").arg(sales->name, salesPc->name, oldSales);
            d << QString("  %1 (to PC \"%2\"): %3 -> access VLAN 20").arg(staff->name, staffPc->name, oldStaff);
            sw->setTrunk(*trunk, true);
            sw->setNativeVlan(*trunk, 1);
            sw->setAllowedVlans(*trunk, {1, 10, 20});
            d << QString("  %1 (to %2 %3): %4 -> trunk, native VLAN 1, allowed VLANs 1,10,20")
                     .arg(trunk->name, router->name, parent->name, oldTrunk);
            // The router: one subinterface per VLAN and a pool for VLAN 10.
            const Ipv4Address gateway10 = Ipv4Address::parse("10.100.10.1").value(), gateway20 = Ipv4Address::parse("10.100.20.1").value();
            for (const auto &x : t.devices()) {
                for (const auto &p : x->interfaces()) {
                    if (p->hasAddress && (p->network().contains(gateway10) || p->network().contains(gateway20)))
                        return QStringList{"10.100.10.0/24 or 10.100.20.0/24 is already in use in the file"};
                }
            }
            Interface *sub10 = nullptr, *sub20 = nullptr;
            router->addSubinterface(*parent, 10, &sub10);
            router->addSubinterface(*parent, 20, &sub20);
            if (!sub10 || !sub20)
                return QStringList{"cannot add subinterfaces"};
            router->setEncapsulation(*sub10, 10);
            router->setEncapsulation(*sub20, 20);
            router->setInterfaceAddress(*sub10, gateway10, 24);
            router->setInterfaceAddress(*sub20, gateway20, 24);
            d << QString("Router \"%1\" (1841): new subinterfaces %2 (encapsulation dot1Q 10, ip address 10.100.10.1 255.255.255.0) and %3 "
                         "(encapsulation dot1Q 20, ip address 10.100.20.1 255.255.255.0); %4 itself is unchanged")
                     .arg(router->name, sub10->name, sub20->name, parent->name);
            DhcpServer &dhcp = router->dhcpServer();
            dhcp.addPool("VLAN10");
            dhcp.setPoolNetwork("VLAN10", Ipv4Network(Ipv4Address::parse("10.100.10.0").value(), 24));
            dhcp.setPoolRouter("VLAN10", gateway10);
            dhcp.setPoolDns("VLAN10", Ipv4Address::parse("8.8.8.8").value());
            dhcp.addExcluded(gateway10, Ipv4Address::parse("10.100.10.10").value());
            d << QString("  ip dhcp excluded-address 10.100.10.1 10.100.10.10; ip dhcp pool VLAN10: network 10.100.10.0 255.255.255.0, "
                         "default-router 10.100.10.1, dns-server 8.8.8.8");
            if (!moved.isEmpty()) {
                d << moved;
                staffPc->setAddress(Ipv4Address::parse("10.100.20.2").value(), 24);
                staffPc->setGateway(gateway20);
                d << QString("PC \"%1\": address 10.100.20.2/24, default gateway 10.100.20.1 (was its old network)").arg(staffPc->name);
            }
            salesPc->setDhcpEnabled(true);
            d << QString("PC \"%1\" (on %2 %3): static address -> DHCP").arg(salesPc->name, sw->name, sales->name);
            t.sim().runUntilIdle();
            return d;
        };
        QCOMPARE(writeRoundOneFile(ab11, QDir(out).filePath("ab11-vlan-dhcp-netsim.pkt"), edit, &edits), QString());
        QFile readme(QDir(out).filePath("README.txt"));
        QVERIFY(readme.open(QIODevice::WriteOnly));
        readme.write("Packet Tracer round 2 -- written by NetSim's own save path\n\n"
                     "ab11-vlan-dhcp-netsim.pkt\n  AB11 Routing.pkt with these edits (and no others):\n");
        for (const QString &line : edits)
            readme.write("  " + line.toUtf8() + "\n");
        readme.write("\nwireless-netsim.pkt: not produced. NetSim cannot add devices, and the decoded Packet Tracer 9 samples have no\n"
                     "AccessPoint-PT or wireless PC (only light-weight access points, tablets and phones, which NetSim keeps as\n"
                     "placeholders). The wireless writer is covered by unit tests only.\n");
        QVERIFY2(edits.size() >= 8, qPrintable(edits.join("; ")));
    }
    // Developer: PKT_ROUND4_OUT (a directory) receives 1-base/base.pkt (NetSim's blank Packet Tracer
    // file, copied unchanged) and README.txt for the user's Packet Tracer check (stop 1).
    void prepareStop1()
    {
        const QString out = qEnvironmentVariable("PKT_ROUND4_OUT");
        if (out.isEmpty())
            QSKIP("set PKT_ROUND4_OUT");
        const QString dir = QDir(out).filePath("1-base");
        QVERIFY(QDir().mkpath(dir));
        const QString target = QDir(dir).filePath("base.pkt");
        QFile::remove(target);
        QVERIFY(QFile::copy(QString(NETSIM_SOURCE_DIR) + "/resources/pt-library/base.pkt", target));
        QFile readme(QDir(dir).filePath("README.txt"));
        QVERIFY(readme.open(QIODevice::WriteOnly | QIODevice::Truncate));
        readme.write(QString::fromUtf8(
            "Stop 1 \xe2\x80\x94 NetSim's blank Packet Tracer file\n"
            "\n"
            "Open base.pkt in Packet Tracer 9.0.1.\n"
            "Check:\n"
            " 1. It opens without any error or \"repaired\" message.\n"
            " 2. Logical view: empty \xe2\x80\x94 no devices, no cables.\n"
            " 3. Physical view: one rack in the wiring closet, holding only the power strip (Power Distribution Device).\n"
            "Pass = all three are true.\n"
            "Then File > Save As \"base-pt.pkt\" in this folder and tell Claude \"stop 1 passed\" (or what you saw).\n").toUtf8());
    }
    // Developer: PKT_ROUND4_OUT (a directory) receives 2-clone/pc-and-2911.pkt (a 2911 "R1" and a PC-PT
    // "PC-A" cloned from the library, saved from scratch) and README.txt for the user's Packet Tracer
    // check (stop 2). Runs outside ctest, so it loads the library from the source tree.
    void prepareStop2()
    {
        const QString out = qEnvironmentVariable("PKT_ROUND4_OUT");
        if (out.isEmpty())
            QSKIP("set PKT_ROUND4_OUT");
        PtTemplateLibrary library({QString(NETSIM_SOURCE_DIR) + "/resources/pt-library"});
        Topology t;
        addModel(t, "PC-PT", "PC-A", 150, 300);
        auto *router = dynamic_cast<Router *>(addModel(t, "2911", "R1", 450, 150));
        QVERIFY(router);
        IosSession s(*router);
        for (const char *line : {"enable", "configure terminal", "hostname R1", "end"})
            s.execute(line);
        PtIds ids(2);
        const PktExport saved = exportPacketTracerFromScratch(t, 0, &library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(consistencyOf(saved), QStringList());
        QCOMPARE(countAll(*saved.document->root, u"DEVICE"), 3); // the base's power strip and the two
        const QString dir = QDir(out).filePath("2-clone");
        QVERIFY(QDir().mkpath(dir));
        QFile pkt(QDir(dir).filePath("pc-and-2911.pkt"));
        QVERIFY(pkt.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(pkt.write(encodePktFile(saved.xml)) > 0);
        pkt.close();
        QFile readme(QDir(dir).filePath("README.txt"));
        QVERIFY(readme.open(QIODevice::WriteOnly | QIODevice::Truncate));
        readme.write(QString::fromUtf8(
            "Stop 2 \xe2\x80\x94 two devices made by NetSim\n"
            "\n"
            "Open pc-and-2911.pkt in Packet Tracer 9.0.1.\n"
            "Check:\n"
            " 1. It opens without any error or \"repaired\" message.\n"
            " 2. Logical view: a router \"R1\" and a PC \"PC-A\", both switched on.\n"
            " 3. R1 > CLI: the prompt is R1>, and \"enable\" then \"show running-config\" shows \"hostname R1\".\n"
            " 4. Physical view: R1 sits in the rack under the power strip; PC-A stands in the office in the first desk spot.\n"
            "Pass = all four are true.\n"
            "Then File > Save As \"pc-and-2911-pt.pkt\" in this folder and tell Claude \"stop 2 passed\" (or what you saw).\n").toUtf8());
        readme.close();
    }
    // Developer: PKT_ROUND4_OUT (a directory) and PKT_AB11 write 3-cables/lab-2911-2960-pc.pkt (a router, a
    // switch and a computer cabled, saved from scratch), 3-cables/ab11-plus.pkt (AB11 opened, plus a switch and
    // two cabled computers) and README.txt for the user's Packet Tracer check (stop 3). Runs outside ctest, so
    // it loads the library from the source tree. AB11 is only read.
    void prepareStop3()
    {
        const QString out = qEnvironmentVariable("PKT_ROUND4_OUT"), ab11 = qEnvironmentVariable("PKT_AB11");
        if (out.isEmpty() || ab11.isEmpty())
            QSKIP("set PKT_ROUND4_OUT and PKT_AB11");
        PtTemplateLibrary library({QString(NETSIM_SOURCE_DIR) + "/resources/pt-library"});
        const QString dir = QDir(out).filePath("3-cables");
        QVERIFY(QDir().mkpath(dir));
        const auto writeFile = [&](const QString &name, const QByteArray &bytes) {
            QFile file(QDir(dir).filePath(name));
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
            QVERIFY(file.write(bytes) > 0);
        };
        // (a) from scratch: 2911 R1 - 2960 S1 - PC0
        {
            Topology t;
            auto *router = dynamic_cast<Router *>(addModel(t, "2911", "R1", 450, 150));
            Device *sw = addModel(t, "2960-24TT", "S1", 300, 300);
            auto *pc = dynamic_cast<Pc *>(addModel(t, "PC-PT", "PC0", 150, 450));
            QVERIFY(router && sw && pc);
            IosSession s(*router);
            for (const char *line : {"enable", "configure terminal", "interface GigabitEthernet0/0",
                                     "ip address 192.168.1.1 255.255.255.0", "no shutdown", "end"})
                s.execute(line);
            QVERIFY(pc->setAddress(Ipv4Address::parse("192.168.1.10").value(), 24).ok);
            QVERIFY(pc->setGateway(Ipv4Address::parse("192.168.1.1").value()).ok);
            QVERIFY(t.connect(*router->interface("GigabitEthernet0/0"), *sw->interface("GigabitEthernet0/1"), CableType::CopperStraight).ok);
            QVERIFY(t.connect(*sw->interface("FastEthernet0/1"), pc->nic(), CableType::CopperStraight).ok);
            t.sim().runUntilIdle();
            PtIds ids(3);
            const PktExport saved = exportPacketTracerFromScratch(t, 0, &library, &ids);
            QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
            QCOMPARE(saved.warnings, QStringList());
            QCOMPARE(consistencyOf(saved), QStringList());
            writeFile("lab-2911-2960-pc.pkt", encodePktFile(saved.xml));
        }
        // (b) AB11 opened, plus S-New, PC-New1 and PC-New2
        {
            QByteArray data;
            QVERIFY(readAll(ab11, &data));
            Topology t;
            const PktImport import = importAny(data, t);
            QVERIFY2(import.result.ok, qPrintable(import.result.error));
            t.sim().runUntilIdle();
            const QStringList existing = ptConsistencyProblems(*import.document->root);
            Device *sw = addModel(t, "2960-24TT", "S-New", 200, 200);
            auto *pc1 = dynamic_cast<Pc *>(addModel(t, "PC-PT", "PC-New1", 150, 350));
            auto *pc2 = dynamic_cast<Pc *>(addModel(t, "PC-PT", "PC-New2", 250, 350));
            QVERIFY(sw && pc1 && pc2);
            QVERIFY(pc1->setAddress(Ipv4Address::parse("10.99.0.1").value(), 24).ok);
            QVERIFY(pc2->setAddress(Ipv4Address::parse("10.99.0.2").value(), 24).ok);
            QVERIFY(t.connect(*sw->interface("FastEthernet0/1"), pc1->nic(), CableType::CopperStraight).ok);
            QVERIFY(t.connect(*sw->interface("FastEthernet0/2"), pc2->nic(), CableType::CopperStraight).ok);
            t.sim().runUntilIdle();
            PtIds ids(3);
            const PktExport saved = exportPacketTracer(t, *import.document, 0, &library, &ids);
            QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
            QCOMPARE(saved.warnings, QStringList());
            QStringList added;
            for (const QString &problem : consistencyOf(saved)) {
                if (!existing.contains(problem))
                    added << problem;
            }
            QCOMPARE(added, QStringList());
            writeFile("ab11-plus.pkt", encodePktFile(saved.xml));
        }
        QFile readme(QDir(dir).filePath("README.txt"));
        QVERIFY(readme.open(QIODevice::WriteOnly | QIODevice::Truncate));
        readme.write(QString::fromUtf8(
            "Stop 3 \xe2\x80\x94 cables, and devices added to your lab\n"
            "\n"
            "1. Open lab-2911-2960-pc.pkt. Check: opens without error or \"repaired\" message; R1, S1 and PC0 are on;\n"
            "   after a few seconds all cable dots are green; PC0 > Desktop > Command Prompt: \"ping 192.168.1.1\" gets replies.\n"
            "2. Open ab11-plus.pkt. Check: opens without error or \"repaired\" message; your original devices and cables\n"
            "   look as before; S-New, PC-New1 and PC-New2 are there and cabled; PC-New1: \"ping 10.99.0.2\" gets replies.\n"
            "Pass = everything above is true.\n"
            "Then Save As \"lab-2911-2960-pc-pt.pkt\" and \"ab11-plus-pt.pkt\" in this folder and tell Claude \"stop 3 passed\" (or what you saw).\n").toUtf8());
    }
    // Developer: PKT_ROUND4_OUT (a directory) and PKT_GREIFSWALD write 4-modules/module-fits.pkt (routers and
    // computers with cards fitted by NetSim, saved from scratch), 4-modules/greifswald-one-esw-removed.pkt
    // (Greifswald opened, Router3's HWIC-4ESW slot emptied) and README.txt for the user's Packet Tracer check
    // (stop 4). Each file is opened again: it imports, is consistent, and an unedited save changes nothing.
    // Runs outside ctest, so it loads the library from the source tree. Greifswald is only read.
    void prepareStop4()
    {
        const QString out = qEnvironmentVariable("PKT_ROUND4_OUT"), greifswald = qEnvironmentVariable("PKT_GREIFSWALD");
        if (out.isEmpty() || greifswald.isEmpty())
            QSKIP("set PKT_ROUND4_OUT and PKT_GREIFSWALD");
        PtTemplateLibrary library({QString(NETSIM_SOURCE_DIR) + "/resources/pt-library"});
        const QString dir = QDir(out).filePath("4-modules");
        QVERIFY(QDir().mkpath(dir));
        const auto cli = [](Device &device, const QStringList &lines) {
            IosSession s(device);
            for (const QString &line : QStringList{"enable", "configure terminal"} + lines + QStringList{"end"})
                s.execute(line);
        };
        // (a) from scratch: a card in every kind of slot NetSim fills
        {
            Topology t;
            auto *r1941 = dynamic_cast<Router *>(addModel(t, "1941", "R1941", 450, 150));
            Device *r2911 = addModel(t, "2911", "R2911", 600, 150);
            Device *r4331 = addModel(t, "ISR4331", "R4331", 750, 150);
            Device *r8200 = addModel(t, "PT8200", "R8200", 900, 150);
            auto *r1841 = dynamic_cast<Router *>(addModel(t, "1841", "R1841", 300, 150));
            Device *laptop = addModel(t, "Laptop-PT", "Laptop1", 150, 350);
            Device *pc = addModel(t, "PC-PT", "PC1", 300, 350);
            QVERIFY(r1941 && r2911 && r4331 && r8200 && r1841 && laptop && pc);
            // UNVERIFIED (design §6): a fresh card's power follows the template's first built-in port
            // (the PT8200's is off, so its NIM-2T ports are written off, with " shutdown"); the user's
            // check reports what Packet Tracer shows for Serial0/1/0 and 0/1/1.
            for (const auto &[dev, slot, module] :
                 {std::tuple<Device *, int, const char *>{r1941, 0, "HWIC-1GE-SFP"}, {r1941, 1, "HWIC-2T"}, {r2911, 2, "HWIC-1GE-SFP"},
                  {r2911, 3, "HWIC-2T"}, {r4331, 2, "NIM-2T"}, {r8200, 2, "NIM-2T"}, {r1841, 0, "WIC-2T"}, {r1841, 1, "WIC-1T"},
                  {laptop, 0, "PT-LAPTOP-NM-1W"}, {pc, 0, "PT-HOST-NM-1CGE"}}) {
                const Result fitted = t.setModule(*dev, slot, module);
                QVERIFY2(fitted.ok, qPrintable(dev->name + ": " + fitted.error));
            }
            QVERIFY(r8200->interface("Serial0/1/0") && r8200->interface("Serial0/1/1"));
            QVERIFY(r1841->interface("Serial0/0/0") && r1941->interface("Serial0/1/0"));
            cli(*r1841, {"interface Serial0/0/0", "ip address 10.0.0.1 255.255.255.252", "clock rate 64000", "no shutdown"});
            cli(*r1941, {"interface Serial0/1/0", "ip address 10.0.0.2 255.255.255.252", "no shutdown"});
            QCOMPARE(r1841->interface("Serial0/0/0")->clockRate, quint32(64000));
            // NetSim's serial cables: the first end is the DCE end.
            QVERIFY(t.connect(*r1841->interface("Serial0/0/0"), *r1941->interface("Serial0/1/0"), CableType::Serial).ok);
            t.sim().runUntilIdle();
            PtIds ids(4);
            const PktExport saved = exportPacketTracerFromScratch(t, 0, &library, &ids);
            QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
            QCOMPARE(saved.warnings, QStringList());
            QCOMPARE(consistencyOf(saved), QStringList());
            QStringList problems;
            writeAndReopen(QDir(dir).filePath("module-fits.pkt"), saved.xml, library, &problems);
            if (QTest::currentTestFailed())
                return;
            QCOMPARE(problems, QStringList());
        }
        // (b) Greifswald opened, Router3's HWIC-4ESW slot emptied
        {
            QByteArray original;
            QVERIFY(readAll(greifswald, &original));
            Topology t;
            const PktImport import = importPacketTracerFile(original, t);
            QVERIFY2(import.result.ok, qPrintable(import.result.error));
            t.sim().runUntilIdle();
            const QStringList existing = ptConsistencyProblems(*import.document->root);
            Device *router3 = deviceNamed(t, "Router3");
            QVERIFY(router3);
            int slot = -1;
            for (int i = 0; i < router3->model().slotCount(); ++i) {
                if (router3->unsimulatedModule(i) == "HWIC-4ESW")
                    slot = i;
            }
            QVERIFY2(slot >= 0, "Router3 has no HWIC-4ESW");
            QVERIFY(t.setModule(*router3, slot, QString()).ok);
            QCOMPARE(router3->unsimulatedModule(slot), QString());
            t.sim().runUntilIdle();
            PtIds ids(4);
            const PktExport saved = exportPacketTracer(t, *import.document, 0, &library, &ids);
            QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
            QCOMPARE(saved.warnings, QStringList());
            const auto added = [&](const QStringList &problems) {
                QStringList found;
                for (const QString &problem : problems) {
                    if (!existing.contains(problem))
                        found << problem;
                }
                return found;
            };
            QCOMPARE(added(consistencyOf(saved)), QStringList());
            QStringList problems;
            writeAndReopen(QDir(dir).filePath("greifswald-one-esw-removed.pkt"), saved.xml, library, &problems);
            if (QTest::currentTestFailed())
                return;
            QCOMPARE(added(problems), QStringList());
        }
        QFile readme(QDir(dir).filePath("README.txt"));
        QVERIFY(readme.open(QIODevice::WriteOnly | QIODevice::Truncate));
        readme.write(QString::fromUtf8(
            "Stop 4 \xe2\x80\x94 modules fitted by NetSim\n"
            "\n"
            "1. Open module-fits.pkt. Check: opens without error or \"repaired\" message; every device is on.\n"
            "   In each router's Physical tab the cards are in these slots: R1941 HWIC-1GE-SFP + HWIC-2T; R2911 cards in\n"
            "   slots 2 and 3; R4331 NIM-2T; R8200 NIM-2T; R1841 WIC-2T + WIC-1T. Laptop1 has the wireless card, PC1 the gigabit card.\n"
            "   \"show ip interface brief\" on each router lists the card ports (Serial0/1/0, GigabitEthernet0/0/0, ...).\n"
            "   R8200: note whether Serial0/1/0 and Serial0/1/1 show \"administratively down\" or not (either is fine; tell Claude which).\n"
            "   The serial cable R1841\xe2\x80\x93R1941 turns green; R1841: \"ping 10.0.0.2\" gets replies.\n"
            "2. Open greifswald-one-esw-removed.pkt. Check: opens without error; Router3 (R\xc3\xbcgen-R1) has an empty slot\n"
            "   where the HWIC-4ESW was; the other routers keep theirs; nothing else changed.\n"
            "Pass = everything above is true and Packet Tracer repaired nothing (no card missing, no port renamed).\n"
            "Then Save As \"module-fits-pt.pkt\" and \"greifswald-one-esw-removed-pt.pkt\" here and tell Claude \"stop 4 passed\" (or what you saw).\n").toUtf8());
    }
    // Developer: PKT_ROUND4_OUT (a directory), PKT_AB11 and PKT_GREIFSWALD write 5-lab/ for the user's Packet
    // Tracer check (stop 5): netsim-lab.pkt (every model the library holds, two racks, wireless, a pinging
    // chain, saved from scratch), netsim-lab-wireless-changed.pkt (that file opened again, SSID and key
    // changed), greifswald-esw-kept.pkt and ab11-dhcp-to-static.pkt (round 3's edits) and README.txt. Each
    // file is opened again: it imports, is consistent, and an unedited save changes nothing. Runs outside
    // ctest, so it loads the library from the source tree. The labs are only read.
    void prepareStop5()
    {
        const QString out = qEnvironmentVariable("PKT_ROUND4_OUT"), ab11 = qEnvironmentVariable("PKT_AB11"),
                      greifswald = qEnvironmentVariable("PKT_GREIFSWALD");
        if (out.isEmpty() || ab11.isEmpty() || greifswald.isEmpty())
            QSKIP("set PKT_ROUND4_OUT, PKT_AB11 and PKT_GREIFSWALD");
        PtTemplateLibrary library({QString(NETSIM_SOURCE_DIR) + "/resources/pt-library"});
        const QString dir = QDir(out).filePath("5-lab");
        QVERIFY(QDir().mkpath(dir));
        const QString labPath = QDir(dir).filePath("netsim-lab.pkt");
        // The problems a saved file adds to those its original had.
        const auto added = [](const QStringList &problems, const QStringList &existing) {
            QStringList found;
            for (const QString &problem : problems) {
                if (!existing.contains(problem))
                    found << problem;
            }
            return found;
        };
        // (a) from scratch: every model the library holds, named after its model
        QStringList extraSwitches; // the rack's filling, when the models alone do not fill it
        {
            Topology t;
            int rackDevices = 0, rackUnits = 0, i = 0;
            const auto add = [&](const QString &model, const QString &name) {
                Device *dev = addModel(t, model, name, 100 + (i % 10) * 130, 100 + (i / 10) * 130);
                ++i;
                const DeviceModel *found = findModel(model);
                const auto tpl = found ? library.deviceTemplate(found->ptType, model) : std::nullopt;
                if (dev && tpl && tpl->containerKind == PtContainerKind::Rack) {
                    ++rackDevices;
                    rackUnits += library.rackHeight(model);
                }
                return dev;
            };
            for (const DeviceModel &model : deviceModels()) {
                // Laptop-PT is Laptop1 and Laptop2 below; the access point named after its model is the lab's.
                if (model.inPtLibrary && model.id != "Laptop-PT")
                    QVERIFY2(add(model.id, model.id), qPrintable(model.id));
            }
            Device *ie3400 = deviceNamed(t, "IE-3400");
            QVERIFY(deviceNamed(t, "3650-24PS") && deviceNamed(t, "IE-9320") && ie3400);
            // A second IE-3400 shares the first one's cabinet, next to it (stop 5 re-check).
            QVERIFY(add("IE-3400", "IE-3400-2"));
            // Enough rack devices for the first rack to fill up (design §4): the next one starts a second rack.
            for (int n = 2; rackDevices < 16 || rackUnits < library.rackCapacity(); ++n) {
                extraSwitches << QString("2960-24TT-%1").arg(n);
                QVERIFY(add("2960-24TT", extraSwitches.last()));
            }
            // A hub with a seventh port.
            Device *hub = deviceNamed(t, "Hub-PT");
            QVERIFY(hub);
            QVERIFY(t.setModule(*hub, 6, "PT-REPEATER-NM-1CFE").ok);
            QCOMPARE(portNamesOf(*hub).size(), qsizetype(7));
            // A wireless network: the access point named after its model and Laptop1, apart from the rest.
            auto *ap = dynamic_cast<AccessPoint *>(deviceNamed(t, "AccessPoint-PT"));
            QVERIFY(ap);
            ap->x = 300;
            ap->y = 1500;
            ap->setWireless("NetSimLab", "lab12345");
            auto *laptop1 = dynamic_cast<Pc *>(addModel(t, "Laptop-PT", "Laptop1", 450, 1500));
            QVERIFY(laptop1);
            QVERIFY(t.setModule(*laptop1, 0, "PT-LAPTOP-NM-1W").ok);
            laptop1->nic().ssid = "NetSimLab";
            laptop1->nic().wirelessKey = "lab12345";
            // An access point left at NetSim's defaults and a laptop with a fresh wireless card, nothing set:
            // both hold Packet Tracer's "Default", open, so they join on their own.
            Device *apDefault = addModel(t, "AccessPoint-PT", "AP-Default", 900, 1500);
            auto *laptop2 = dynamic_cast<Pc *>(addModel(t, "Laptop-PT", "Laptop2", 1050, 1500));
            QVERIFY(apDefault && laptop2);
            QVERIFY(t.setModule(*laptop2, 0, "PT-LAPTOP-NM-1W").ok);
            // A 2911 - 2960-24TT - PC-PT chain in 192.168.50.0/24.
            auto *router = dynamic_cast<Router *>(deviceNamed(t, "2911"));
            Device *sw = deviceNamed(t, "2960-24TT");
            auto *pc = dynamic_cast<Pc *>(deviceNamed(t, "PC-PT"));
            QVERIFY(router && sw && pc);
            QCOMPARE(iosErrors(*router, {"interface GigabitEthernet0/0", "ip address 192.168.50.1 255.255.255.0", "no shutdown"}), QString());
            QVERIFY(pc->setAddress(ip("192.168.50.10"), 24).ok);
            QVERIFY(pc->setGateway(ip("192.168.50.1")).ok);
            QVERIFY(t.connect(*router->interface("GigabitEthernet0/0"), *sw->interface("GigabitEthernet0/1"), CableType::CopperStraight).ok);
            QVERIFY(t.connect(*sw->interface("FastEthernet0/1"), pc->nic(), CableType::CopperStraight).ok);
            t.notifyChanged();
            t.sim().runUntilIdle();
            QVERIFY(laptop1->nic().link && laptop1->nic().peer()->device == ap);
            QVERIFY(laptop2->nic().link && laptop2->nic().peer()->device == apDefault);
            PtIds ids(5);
            const PktExport saved = exportPacketTracerFromScratch(t, 0, &library, &ids);
            QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
            QCOMPARE(saved.warnings, QStringList());
            QCOMPARE(consistencyOf(saved), QStringList());
            const ptxml::Element &root = *saved.document->root;
            // Two racks, each with its own Power Distribution Device and devices in the slots below it; the first
            // one with a second strip after 16 devices (design §4). Every strip powers at most 16.
            QList<const ptxml::Element *> racks;
            int strips = 0;
            for (const ptxml::Element *device : devicesOf(root)) {
                if (device->child(u"ENGINE")->textOf(u"TYPE") != "Power Distribution Device")
                    continue;
                ++strips;
                const ptxml::Element *rack = physicalNode(root, *device)->parent->parent;
                QCOMPARE(rack->textOf(u"TYPE"), QString("4"));
                QVERIFY(rack->child(u"CHILDREN")->all(u"NODE").size() >= 2);
                if (!racks.contains(rack))
                    racks << rack;
            }
            QCOMPARE(racks.size(), qsizetype(2));
            QCOMPARE(strips, 3);
            for (const ptxml::Element *rack : racks) {
                QList<QPair<int, QString>> held; // X, name
                for (const ptxml::Element *node : rack->child(u"CHILDREN")->all(u"NODE"))
                    held << qMakePair(node->textOf(u"X").toInt(), node->textOf(u"NAME"));
                std::sort(held.begin(), held.end());
                QStringList line;
                int onStrip = 0;
                for (const auto &[x, name] : held) {
                    line << QString("%1@%2").arg(name).arg(x);
                    onStrip = name.startsWith("Power Distribution Device") ? 0 : onStrip + 1;
                    QVERIFY2(onStrip <= 16, qPrintable(line.join(", ")));
                }
                qInfo().noquote() << "rack:" << line.join(", ");
            }
            // Both IE-3400s in one cabinet, side by side.
            const ptxml::Element *cabinet = physicalNode(root, *deviceNamed(root, "IE-3400"))->parent->parent;
            QCOMPARE(physicalNode(root, *deviceNamed(root, "IE-3400-2"))->parent->parent, cabinet);
            for (const QString &name : {QString("IE-3400"), QString("IE-3400-2")}) {
                const ptxml::Element *cpur = deviceNamed(root, name)->child(u"WORKSPACE")->child(u"PHYSICAL_CPUR");
                qInfo().noquote() << name << "is in" << cabinet->textOf(u"NAME") << "at"
                                  << cpur->textOf(u"ICP_CONTAINER_SCENE_X") << cpur->textOf(u"ICP_CONTAINER_SCENE_Y");
                // Packet Tracer reads the spot from the NODE's ICP_CSX/ICP_CSY only.
                const ptxml::Element *node = physicalNode(root, *deviceNamed(root, name));
                QCOMPARE(node->textOf(u"ICP_CSX"), cpur->textOf(u"ICP_CONTAINER_SCENE_X"));
                QCOMPARE(node->textOf(u"ICP_CSY"), cpur->textOf(u"ICP_CONTAINER_SCENE_Y"));
            }
            // Directly right of IE-3400, at the top: where the user put it in Packet Tracer (stop 5 re-check 2).
            QCOMPARE(physicalNode(root, *deviceNamed(root, "IE-3400-2"))->textOf(u"ICP_CSX"), QString("0.154"));
            QCOMPARE(physicalNode(root, *deviceNamed(root, "IE-3400-2"))->textOf(u"ICP_CSY"), QString("0"));
            QStringList cabinetItems;
            for (const ptxml::Element *item : cabinet->child(u"ICP_ITEMS")->all(u"ICP_ITEM"))
                cabinetItems << item->textOf(u"X_Y");
            QCOMPARE(cabinetItems, QStringList({"0_0", "0.154_0"}));
            QVERIFY(wirelessCommonOf(saved, refOf(*deviceNamed(root, "AccessPoint-PT")), u"WIRELESS_SERVER")->textOf(u"SSID") == "NetSimLab");
            QVERIFY(wirelessCommonOf(saved, refOf(*deviceNamed(root, "Laptop1")), u"WIRELESS_CLIENT")->textOf(u"SSID") == "NetSimLab");
            qInfo().noquote() << t.devices().size() << "devices," << rackDevices << "in racks";
            QStringList problems;
            writeAndReopen(labPath, saved.xml, library, &problems);
            if (QTest::currentTestFailed())
                return;
            QCOMPARE(problems, QStringList());
        }
        // (b) netsim-lab.pkt opened again, the access point and Laptop1 on "NetSimLab2" with "lab67890"
        {
            QByteArray lab;
            QVERIFY(readAll(labPath, &lab));
            Topology t;
            const PktImport import = importPacketTracerFile(lab, t);
            QVERIFY2(import.result.ok, qPrintable(import.result.error));
            t.sim().runUntilIdle();
            auto *ap = dynamic_cast<AccessPoint *>(deviceNamed(t, "AccessPoint-PT"));
            auto *laptop1 = dynamic_cast<Pc *>(deviceNamed(t, "Laptop1"));
            QVERIFY(ap && laptop1);
            QVERIFY(laptop1->nic().link && laptop1->nic().peer()->device == ap);
            ap->setWireless("NetSimLab2", "lab67890");
            laptop1->nic().ssid = "NetSimLab2";
            laptop1->nic().wirelessKey = "lab67890";
            t.notifyChanged();
            t.sim().runUntilIdle();
            QVERIFY(laptop1->nic().link && laptop1->nic().peer()->device == ap);
            PtIds ids(5);
            const PktExport saved = exportPacketTracer(t, *import.document, 0, &library, &ids);
            QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
            QCOMPARE(saved.warnings, QStringList());
            QCOMPARE(consistencyOf(saved), QStringList());
            QString error;
            QByteArray labXml;
            QVERIFY(decodePktFile(lab, &labXml).ok);
            const QString diff = ptxml::diffPktFiles(labXml, saved.xml, &error);
            QVERIFY2(error.isEmpty(), qPrintable(error));
            qInfo().noquote() << diff;
            for (const QString &line : diff.split('\n', Qt::SkipEmptyParts))
                QVERIFY2(line.contains("/WIRELESS_"), qPrintable(line)); // the phase-1 wireless write path only
            QStringList problems;
            writeAndReopen(QDir(dir).filePath("netsim-lab-wireless-changed.pkt"), saved.xml, library, &problems);
            if (QTest::currentTestFailed())
                return;
            QCOMPARE(problems, QStringList());
        }
        // (c) Greifswald with round 3's edits; its HWIC-4ESW cards stay
        GreifswaldEdits edits;
        {
            QByteArray original;
            QVERIFY(readAll(greifswald, &original));
            Topology t;
            const PktImport import = importPacketTracerFile(original, t);
            QVERIFY2(import.result.ok, qPrintable(import.result.error));
            t.sim().runUntilIdle();
            const QStringList existing = ptConsistencyProblems(*import.document->root);
            editGreifswald(t, *import.document, &edits);
            if (QTest::currentTestFailed())
                return;
            const PktExport saved = exportPacketTracer(t, *import.document);
            QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
            QCOMPARE(saved.warnings, QStringList());
            QCOMPARE(added(consistencyOf(saved), existing), QStringList());
            checkGreifswaldEdits(edits, *import.document, saved);
            if (QTest::currentTestFailed())
                return;
            QStringList problems;
            writeAndReopen(QDir(dir).filePath("greifswald-esw-kept.pkt"), saved.xml, library, &problems);
            if (QTest::currentTestFailed())
                return;
            QCOMPARE(added(problems, existing), QStringList());
        }
        // (d) AB11: a computer from static to DHCP and back, in two saves
        Ab11DhcpToStatic ab;
        {
            QByteArray ab11File;
            QVERIFY(readAll(ab11, &ab11File));
            ab11DhcpToStatic(ab11File, &ab);
            if (QTest::currentTestFailed())
                return;
            QString error;
            const auto original = ptxml::parse(ab.original, &error);
            QVERIFY2(original, qPrintable(error));
            QStringList problems;
            writeAndReopen(QDir(dir).filePath("ab11-dhcp-to-static.pkt"), ab.last, library, &problems);
            if (QTest::currentTestFailed())
                return;
            QCOMPARE(added(problems, ptConsistencyProblems(*original)), QStringList());
        }
        // Round 3's edits in plain words: without the file's field names and the edits not made.
        QStringList greifswaldEdits;
        for (QString line : edits.description) {
            if (line.contains("not possible"))
                continue;
            line.remove(QRegularExpression(R"( \((?:hostname line and SYS_NAME|a new LINK)[^)]*\))"));
            greifswaldEdits << "     " + (line.startsWith("  ") ? "  " + line.trimmed() : line);
        }
        QFile readme(QDir(dir).filePath("README.txt"));
        QVERIFY(readme.open(QIODevice::WriteOnly | QIODevice::Truncate));
        readme.write(QString(
            "Stop 5 — a lab built entirely in NetSim, plus three older checks\n"
            "\n"
            "Every device in netsim-lab.pkt is named after its model (\"2911\", \"PC-PT\", ...), apart from Laptop1, Laptop2,\n"
            "AP-Default and IE-3400-2"
            + (extraSwitches.isEmpty() ? QString() : ", and the extra switches " + extraSwitches.join(", ")) + ".\n"
            "\n"
            "1. netsim-lab.pkt: opens without error or \"repaired\" message; every device is on (the 3650 too); Physical\n"
            "   view: two racks, the first with a second power strip after 16 devices; IE-3400 and IE-3400-2 side by side\n"
            "   in one industrial cabinet;\n"
            "   the hub (Hub-PT) shows 7 ports; Laptop1 connects to the access point \"AccessPoint-PT\" (NetSimLab);\n"
            "   the PC \"PC-PT\" pings 192.168.50.1.\n"
            "2. netsim-lab.pkt, Laptop2 (a fresh wireless card, nothing set): NetSim expects Laptop2 to connect to\n"
            "   AP-Default; does it? Tell Claude yes/no (and to which access point, if another one).\n"
            "3. netsim-lab-wireless-changed.pkt: the access point and laptop use \"NetSimLab2\" with key \"lab67890\"\n"
            "   and the laptop connects.\n"
            "4. greifswald-esw-kept.pkt: the HWIC-4ESW cards are still in every router; the edits listed in round 3 are there:\n"
            + greifswaldEdits.join('\n') + "\n"
            + QString("5. ab11-dhcp-to-static.pkt: %1 shows Static, %2 / %3, gateway %4, and pings it.\n")
                  .arg(ab.pcName, ab.address.toString(), Ipv4Network(ab.address, ab.prefix).mask().toString(), ab.gateway.toString())
            + "6. Optional: if you have a real Packet Tracer activity (.pka): open it in NetSim (File → Open) and tell Claude\n"
              "   whether it opens. Not needed for \"pass\".\n"
              "Pass = items 1 to 5 are true and Packet Tracer repaired nothing.\n"
              "Then Save As each file with \"-pt\" added to its name, in this folder, and tell Claude \"stop 5 passed\" (or what you saw).\n")
                         .toUtf8());
    }
    // Developer: PKT_ROUND3_OUT (a directory), PKT_GREIFSWALD and PKT_AB11 write the round-3 files
    // for Packet Tracer (what rounds 1 and 2 did not check: hostname, umlaut name, description,
    // interface state, clock rate, routes, DHCP relay, a new serial cable; a computer from DHCP back
    // to static), NetSim's diff of each against its original and README.txt. The originals are only
    // read.
    void prepareRoundThree()
    {
        const QString out = qEnvironmentVariable("PKT_ROUND3_OUT");
        const QString greifswald = qEnvironmentVariable("PKT_GREIFSWALD"), ab11 = qEnvironmentVariable("PKT_AB11");
        if (out.isEmpty() || greifswald.isEmpty() || ab11.isEmpty())
            QSKIP("set PKT_ROUND3_OUT, PKT_GREIFSWALD and PKT_AB11");
        QVERIFY(QDir().mkpath(out));
        const auto write = [&](const QString &name, const QByteArray &original, const QByteArray &xml) {
            QFile file(QDir(out).filePath(name + ".pkt"));
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(encodePktFile(xml)) > 0);
            file.close();
            QString error;
            const QString differences = ptxml::diffPktFiles(original, xml, &error); // what --pkt-diff prints
            QVERIFY2(error.isEmpty(), qPrintable(error));
            QFile diff(QDir(out).filePath(name + ".diff.txt"));
            QVERIFY(diff.open(QIODevice::WriteOnly));
            diff.write(differences.isEmpty() ? QByteArray("(no differences)\n") : differences.toUtf8() + "\n");
        };
        QStringList readme = {"Packet Tracer round 3 -- written by NetSim's own save path", ""};

        // ---- (a) Greifswald_Rostock_Putbus.pkt ----
        QByteArray original;
        QVERIFY(readAll(greifswald, &original));
        Topology t;
        PktImport import = importPacketTracerFile(original, t);
        QVERIFY2(import.result.ok, qPrintable(import.result.error));
        t.sim().runUntilIdle();
        const PktDocument &doc = *import.document;
        GreifswaldEdits edits;
        editGreifswald(t, doc, &edits);
        if (QTest::currentTestFailed())
            return;
        QStringList d = edits.description;
        PktExport saved = exportPacketTracer(t, doc);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        for (const QString &w : saved.warnings)
            d << "warning: " + w;
        QByteArray originalXml;
        QVERIFY(decodePktFile(original, &originalXml).ok);
        write("greifswald-netsim", originalXml, saved.xml);
        checkGreifswaldEdits(edits, doc, saved);
        if (QTest::currentTestFailed())
            return;
        readme << "greifswald-netsim.pkt" << "  Greifswald_Rostock_Putbus.pkt with these edits (and no others):";
        for (const QString &line : d)
            readme << "  " + line;
        readme << QString("  Left alone on purpose: the HWIC-4ESW cards and their ports (%1); their lines and cables must be exactly as "
                          "before.")
                      .arg(edits.esw.isEmpty() ? QString("none in the file") : edits.esw.join("; "))
               << "  Check in Packet Tracer: the file opens without an error; the router is labelled \"Rügen-R1\" (logical and physical"
               << "  view) and its CLI prompt is Ruegen-R1; show running-config has the LAN port's description, address, helper"
               << "  address and no \"shutdown\", the DCE serial port's \"clock rate 64000\", both new ip route lines (show ip route"
               << "  lists them once the LAN port is up), and the HWIC-4ESW ports unchanged; the LAN port's link to the switch comes up;"
               << "  the new serial cable is there with the clock symbol at the DCE end (it stays red: both its ports are shut down"
               << "  and unaddressed, as in the original); then Save As greifswald-pt.pkt here."
               << "";

        // ---- (b) AB11 Routing.pkt: a computer to DHCP and back to static, in two saves ----
        QByteArray ab11File;
        QVERIFY(readAll(ab11, &ab11File));
        Ab11DhcpToStatic ab;
        ab11DhcpToStatic(ab11File, &ab);
        if (QTest::currentTestFailed())
            return;
        const QString &pcName = ab.pcName;
        const Ipv4Address address = ab.address, gateway = ab.gateway;
        const int prefix = ab.prefix;
        write("ab11-dhcp-to-static-netsim", ab.original, ab.last);
        // The intermediate save is not handed over; its diffs show the two steps.
        QString error;
        QFile steps(QDir(out).filePath("ab11-dhcp-to-static-steps.diff.txt"));
        QVERIFY(steps.open(QIODevice::WriteOnly));
        steps.write("Save 1 (" + pcName.toUtf8() + " static -> DHCP) against AB11 Routing.pkt:\n"
                    + ptxml::diffPktFiles(ab.original, ab.step, &error).toUtf8() + "\n\nSave 2 (opened again, " + pcName.toUtf8()
                    + " DHCP -> static) against save 1:\n" + ptxml::diffPktFiles(ab.step, ab.last, &error).toUtf8() + "\n");
        readme << "ab11-dhcp-to-static-netsim.pkt"
               << "  AB11 Routing.pkt saved twice by NetSim (only the second save is handed over):"
               << QString("  Save 1: PC \"%1\" static %2/%3 (gateway %4) -> DHCP. NetSim writes Packet Tracer's DHCP form: PORT IP, SUBNET "
                          "and PORT_GATEWAY empty, PORT_DHCP_ENABLE true, UP_METHOD 5 -> 1.")
                      .arg(pcName, address.toString())
                      .arg(prefix)
                      .arg(gateway.toString())
               << QString("  Save 2: save 1 opened again in NetSim, PC \"%1\" DHCP -> static %2/%3, gateway %4 (its original values). "
                          "NetSim writes PORT_DHCP_ENABLE false, UP_METHOD 1 -> 5 and the address fields.")
                      .arg(pcName, address.toString())
                      .arg(prefix)
                      .arg(gateway.toString())
               << "  ab11-dhcp-to-static-netsim.diff.txt is the handed-over file against the original; "
                  "ab11-dhcp-to-static-steps.diff.txt shows both saves."
               << QString("  Check in Packet Tracer: the file opens without an error; PC \"%1\" Desktop > IP Configuration shows Static with "
                          "%2 / %3 and gateway %4; it pings its gateway; then Save As ab11-dhcp-to-static-pt.pkt here.")
                      .arg(pcName, address.toString(), Ipv4Network(address, prefix).mask().toString(), gateway.toString())
               << "";

        readme << "wireless-lab.pkt -- please build this in Packet Tracer 9.0.1 (NetSim cannot add devices yet, and no file so far"
               << "has an access point or a wireless computer):"
               << "  1. Add one AccessPoint-PT and one Laptop-PT."
               << "  2. Laptop: Physical tab, power it off, drag the PT-LAPTOP-NM-1CFE card out, drag PT-LAPTOP-NM-1W in (this card,"
               << "     not WPC300N: NetSim simulates PT-LAPTOP-NM-1W), power it on."
               << "  3. Access point, Config > Port 1: SSID \"Lab\", authentication WPA2-PSK, key \"lab12345\" (encryption AES)."
               << "  4. Laptop, Config > Wireless0: SSID \"Lab\", WPA2-PSK, key \"lab12345\" (AES); check it associates."
               << "  5. Save it as wireless-lab.pkt in this folder. NetSim will then change the SSID and key and hand it back.";
        QFile file(QDir(out).filePath("README.txt"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(readme.join('\n').toUtf8() + "\n");
        qInfo().noquote() << readme.join('\n');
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
    // Optional, with PKT_SAMPLE: a route added on the first addressed router and one of its
    // interfaces readdressed change those LINEs and the PORT's IP, nothing else.
    void realFileRouterEditStaysLocal()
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
        Router *router = nullptr;
        Interface *iface = nullptr;
        for (const auto &d : t.devices()) {
            if (d->kind() != DeviceKind::Router || !import.document->device(import.document->deviceRef.value(d->id())))
                continue;
            for (const auto &candidate : d->interfaces()) {
                if (!iface && !candidate->isVirtual() && candidate->hasAddress && candidate->network().prefix() <= 29) {
                    router = dynamic_cast<Router *>(d.get());
                    iface = candidate.get();
                }
            }
        }
        if (!router)
            QSKIP("no addressed router in the file");
        const Ipv4Network network = iface->network();
        const Ipv4Address last(network.broadcast().value() - 1), first(network.address().value() + 1);
        const Ipv4Address moved = iface->address == last ? first : last;
        const Ipv4Address nextHop = iface->address == first ? Ipv4Address(first.value() + 1) : first;
        QVERIFY(router->setInterfaceAddress(*iface, moved, network.prefix()).ok);
        QVERIFY(router->addStaticRoute(Ipv4Network(ip("10.250.0.0"), 16), nextHop).ok);
        qInfo().noquote() << router->name << iface->name << "->" << moved.toString() << "route via" << nextHop.toString();
        const PktExport saved = exportPacketTracer(t, *import.document);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QString error;
        const auto written = ptxml::parse(saved.xml, &error);
        QVERIFY2(written, qPrintable(error));
        const QStringList diff = ptxml::diff(*import.document->root, *written);
        for (const QString &line : diff)
            qInfo().noquote() << " " << line;
        QCOMPARE(saved.warnings, QStringList());
        QCOMPARE(diff.size(), 3); // the PORT's IP, the address line, the route
        QCOMPARE(diff.filter("/RUNNINGCONFIG").size(), 2);
        QCOMPARE(diff.filter("/IP: ").size(), 1);
        const QStringList lines = configLines(*saved.document->root, import.document->deviceRef.value(router->id()));
        const int route = int(lines.indexOf("ip route 10.250.0.0 255.255.0.0 " + nextHop.toString()));
        QVERIFY(route > 0);
        qInfo().noquote() << "  placed:" << lines.mid(route - 2, 5).join(" | ");
        QVERIFY(lines[route - 1].startsWith("ip route") || lines[route - 1] == "ip classless");
    }
    // Optional, with PKT_SAMPLE: one router–switch cable removed and another switch deleted. Only
    // removals follow, and nothing names the switch afterwards.
    void realFileCableAndDeviceRemoval()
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
        const PktDocument &doc = *import.document;
        const auto isSwitch = [](const Device *d) { return d->kind() == DeviceKind::Switch || d->kind() == DeviceKind::MultilayerSwitch; };
        Link *cable = nullptr;
        for (const auto &l : t.links()) {
            const Device *a = l->a->device, *b = l->b->device;
            if (!cable && doc.linkKey.contains(l->id)
                && ((a->kind() == DeviceKind::Router && isSwitch(b)) || (b->kind() == DeviceKind::Router && isSwitch(a))))
                cable = l.get();
        }
        if (!cable)
            QSKIP("no router-switch cable in the file");
        const Device *cabled = isSwitch(cable->a->device) ? cable->a->device : cable->b->device;
        Device *doomed = nullptr;
        for (const auto &d : t.devices()) {
            if (!doomed && isSwitch(d.get()) && d.get() != cabled && doc.device(doc.deviceRef.value(d->id())))
                doomed = d.get();
        }
        if (!doomed)
            QSKIP("no second switch in the file");
        const QString ref = doc.deviceRef.value(doomed->id());
        qInfo().noquote() << "removed cable" << cable->a->device->name << cable->a->name << "-" << cable->b->device->name
                          << cable->b->name << "| deleted" << doomed->name << ref;
        t.removeLink(cable->id);
        t.removeDevice(doomed->id());
        const PktExport saved = exportPacketTracer(t, doc);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QString error;
        const auto written = ptxml::parse(saved.xml, &error);
        QVERIFY2(written, qPrintable(error));
        const QStringList diff = ptxml::diff(*doc.root, *written);
        for (const QString &line : diff)
            qInfo().noquote() << " " << line;
        QCOMPARE(saved.warnings, QStringList());
        for (const QString &line : diff)
            QVERIFY2(line.endsWith(": removed"), qPrintable(line));
        QCOMPARE(mentions(*written, ref, {}), QStringList());
        const QString physical = doc.device(ref)->child(u"WORKSPACE")->textOf(u"PHYSICAL");
        QCOMPARE(mentions(*written, physical, physical.section(',', -1)), QStringList());
    }
    // Optional, with PKT_SAMPLE: a 2960-24TT and two PCs cabled to it are saved into the file
    // without new consistency problems, and the file opens again with them.
    void realFileTakesNewDevices()
    {
        const QByteArray path = qgetenv("PKT_SAMPLE");
        if (path.isEmpty())
            QSKIP("PKT_SAMPLE not set");
        QByteArray data;
        QVERIFY(readAll(QString::fromLocal8Bit(path), &data));
        Topology t;
        const PktImport import = importAny(data, t);
        QVERIFY2(import.result.ok, qPrintable(import.result.error));
        t.sim().runUntilIdle();
        const QStringList existing = ptConsistencyProblems(*import.document->root);
        const size_t devices = t.devices().size(), links = t.links().size();
        Device *sw = addModel(t, "2960-24TT", "NetSim Switch", 200, 200);
        auto *pc1 = static_cast<Pc *>(addModel(t, "PC-PT", "NetSim PC1", 150, 350));
        auto *pc2 = static_cast<Pc *>(addModel(t, "PC-PT", "NetSim PC2", 250, 350));
        QVERIFY(sw && pc1 && pc2);
        QVERIFY(t.connect(pc1->nic(), *sw->interface("FastEthernet0/1")).ok);
        QVERIFY(t.connect(pc2->nic(), *sw->interface("FastEthernet0/2")).ok);
        PtIds ids(7);
        const PktExport saved = exportPacketTracer(t, *import.document, 0, &m_library, &ids);
        QVERIFY2(saved.result.ok, qPrintable(saved.result.error));
        QCOMPARE(saved.warnings, QStringList());
        QStringList added;
        for (const QString &problem : consistencyOf(saved)) {
            if (!existing.contains(problem))
                added << problem;
        }
        QCOMPARE(added, QStringList());

        Topology reopened;
        const PktImport again = importPacketTracerXml(saved.xml, reopened);
        QVERIFY2(again.result.ok, qPrintable(again.result.error));
        QCOMPARE(reopened.devices().size(), devices + 3);
        QCOMPARE(reopened.links().size(), links + 2);
        QVERIFY(deviceNamed(reopened, "NetSim Switch") && deviceNamed(reopened, "NetSim PC1") && deviceNamed(reopened, "NetSim PC2"));
        const QStringList cables = cablesOf(reopened);
        QCOMPARE(cables.filter("NetSim Switch FastEthernet0/1 ").size(), qsizetype(1)); // not 0/10 to 0/19
        QCOMPARE(cables.filter("NetSim Switch FastEthernet0/2 ").size(), qsizetype(1));
        QCOMPARE(cables.filter("NetSim PC").size(), qsizetype(2));
    }
};

QTEST_APPLESS_MAIN(TestPktExport)
#include "tst_pktexport.moc"
