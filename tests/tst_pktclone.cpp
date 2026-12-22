#include "core/catalog.h"
#include "core/pktcheck.h"
#include "core/pktclone.h"
#include "core/pktdocument.h"
#include "core/pktexport.h"
#include "core/pktfile.h"
#include "core/pktlibrary.h"
#include "core/pktports.h"
#include "core/ptxml.h"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QtTest>

#include <optional>

using namespace sim;
using ptxml::Element;

namespace {

const QString kShipped = QStringLiteral(NETSIM_SOURCE_DIR) + "/resources/pt-library";
const QString kHostClockId = "0xff:FF:FF:FF:FE:FF:FF:F0";

std::unique_ptr<Element> readPkt(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return nullptr;
    QByteArray xml;
    if (!decodePktFile(file.readAll(), &xml).ok)
        return nullptr;
    QString error;
    return ptxml::parse(xml, &error);
}

void collectNamed(Element &e, QStringView name, std::vector<Element *> &out)
{
    if (e.name == name)
        out.push_back(&e);
    for (const auto &c : e.children)
        collectNamed(*c, name, out);
}
std::vector<Element *> allNamed(Element &e, QStringView name)
{
    std::vector<Element *> out;
    collectNamed(e, name, out);
    return out;
}

Element *nodeWithUuid(Element &root, const QString &uuid)
{
    for (const auto &child : root.children) {
        if (child->name == u"NODE" && child->textOf(u"UUID_STR") == uuid)
            return child.get();
        if (Element *found = nodeWithUuid(*child, uuid))
            return found;
    }
    return nullptr;
}

// Every value of a device and its NODE that must be unique, as "<kind>:<value>".
QSet<QString> uniqueValues(Element &device, Element &node)
{
    QSet<QString> out;
    const auto add = [&](const char *name, const QString &kind) {
        for (Element *e : allNamed(device, QString::fromLatin1(name))) {
            const QString value = e->text.trimmed();
            if (!value.isEmpty())
                out.insert(kind + ":" + value);
        }
    };
    add("SAVE_REF_ID", "ref");
    add("DEV_ADDR", "addr");
    add("MEM_ADDR", "addr");
    add("MACADDRESS", "mac");
    add("BIA", "mac");
    add("BUILD_IN_ADDR", "mac");
    add("SERIALNUMBER", "serial");
    add("ORIGINAL_DEVICE_UUID", "uuid");
    add("BEACON_UUID", "uuid");
    add("PARTIAL_DUID", "duid");
    add("IAID", "iaid");
    out.insert("uuid:" + node.textOf(u"UUID_STR"));
    return out;
}

QStringList common(const QSet<QString> &a, const QSet<QString> &b)
{
    QStringList out = QSet<QString>(a).intersect(b).values();
    out.sort();
    return out;
}

// The PORTs below the device's ENGINE/MODULE that carry a MAC, in document order.
std::vector<Element *> modulePorts(Element &device)
{
    std::vector<Element *> out;
    for (Element *port : allNamed(*device.child(u"ENGINE")->child(u"MODULE"), u"PORT"))
        if (!port->textOf(u"MACADDRESS").isEmpty())
            out.push_back(port);
    return out;
}

QString licenseSerial(const Element &engine)
{
    static const QRegularExpression udi(R"(^\s*license udi pid \S+ sn (\S+)\s*$)");
    for (const Element *line : engine.child(u"RUNNINGCONFIG")->all(u"LINE")) {
        const auto match = udi.match(line->text);
        if (match.hasMatch())
            return match.captured(1);
    }
    return {};
}

// Twenty values of each generator, joined.
QString sequence(PtIds &ids)
{
    QStringList out;
    for (int i = 0; i < 20; ++i)
        out << ids.saveRefId() << ids.memoryAddress() << ids.uuid() << ids.mac() << ids.macBlock()
            << ids.serial("FTX1524EKVV-") << ids.hexGroups(4, '-', true) << ids.iaid();
    return out.join(' ');
}

Element *devicesOf(Element &root)
{
    return root.child(u"NETWORK")->child(u"DEVICES");
}

// The physical NODE of a DEVICE: the last uuid of WORKSPACE/PHYSICAL.
Element *nodeOf(Element &root, const Element &device)
{
    return nodeWithUuid(*root.child(u"PHYSICALWORKSPACE"), device.child(u"WORKSPACE")->textOf(u"PHYSICAL").section(',', -1));
}

// The NODE whose CHILDREN hold `node`.
Element *containerOf(const Element *node)
{
    return node->parent->parent;
}

// The first rack inside the NODE HOMERACK names (the main wiring closet).
Element *homeRack(Element &root)
{
    Element *workspace = root.child(u"PHYSICALWORKSPACE");
    Element *closet = nodeWithUuid(*workspace, workspace->textOf(u"HOMERACK").section(',', -1));
    for (Element *node : closet->child(u"CHILDREN")->all(u"NODE"))
        if (node->textOf(u"TYPE") == "4")
            return node;
    return nullptr;
}

QString nodeName(Element &root, const Element &device)
{
    return nodeOf(root, device)->textOf(u"NAME");
}

QString engineName(const Element &device)
{
    return device.child(u"ENGINE")->textOf(u"NAME");
}

std::vector<Element *> racks(Element &root)
{
    std::vector<Element *> out;
    for (Element *node : allNamed(*root.child(u"PHYSICALWORKSPACE"), u"NODE"))
        if (node->textOf(u"TYPE") == "4")
            out.push_back(node);
    return out;
}

// The indented lines of the running-config block `header`; null without such a block.
std::optional<QStringList> configBlock(const Element &engine, const QString &header)
{
    const std::vector<Element *> lines = engine.child(u"RUNNINGCONFIG")->all(u"LINE");
    for (size_t i = 0; i < lines.size(); ++i) {
        if (lines[i]->text != header)
            continue;
        QStringList body;
        while (++i < lines.size() && lines[i]->text.startsWith(' '))
            body << lines[i]->text;
        return body;
    }
    return std::nullopt;
}

// Every running-config line naming `port` itself or one of its sub-interfaces.
QStringList linesNaming(const Element &engine, const QString &port)
{
    QStringList out;
    for (const Element *line : engine.child(u"RUNNINGCONFIG")->all(u"LINE"))
        if (line->text == "interface " + port || line->text.startsWith("interface " + port + "."))
            out << line->text;
    return out;
}

// The ports of removable slot `slot`, by name.
QStringList slotPortNames(Element &device, int slot)
{
    QStringList out;
    for (const PtPortRef &ref : ptPortNames(*device.child(u"ENGINE")))
        if (ref.slotIndex == slot)
            out << ref.name;
    return out;
}

PtPortRef portNamed(Element &device, const QString &name)
{
    for (const PtPortRef &ref : ptPortNames(*device.child(u"ENGINE")))
        if (ref.name == name)
            return ref;
    return {};
}

// The first built-in port with a MAC that is not serial.
QString firstBuiltInEthernetMac(Element &device)
{
    for (const PtPortRef &ref : ptPortNames(*device.child(u"ENGINE")))
        if (ref.slotIndex < 0 && ref.ptType != "eSerial" && ref.ptType != "eSmartSerial"
            && !ref.port->textOf(u"MACADDRESS").isEmpty())
            return ref.port->textOf(u"MACADDRESS");
    return {};
}

// The texts of the DHCP and DHCPv6 entries, DHCP server ports and NDv6 entries that name a port.
QStringList dhcpPortNames(Element &device)
{
    QStringList out;
    Element *engine = device.child(u"ENGINE");
    const auto gather = [&](const char *top, const char *entry, const char *leaf) {
        if (Element *e = engine->child(QString::fromLatin1(top)))
            for (Element *found : allNamed(*e, QString::fromLatin1(entry)))
                out << QString::fromLatin1(top) + "=" + found->textOf(QString::fromLatin1(leaf));
    };
    gather("DHCP_CLIENT", "PORT_DATA_ENTRY", "PORT");
    gather("DHCPV6_MAIN", "PORT", "PORT_NAME");
    gather("DHCP_SERVERS", "ASSOCIATED_PORT", "NAME");
    gather("NDV6", "PORT_DATA_PAIR", "PORT_NAME");
    return out;
}

// What a DHCP-configured host holds for its port (as missing_devices.pkt "Laptop0" has it).
void addDhcpEntries(Element &device, const QString &port)
{
    Element *engine = device.child(u"ENGINE");
    engine->child(u"DHCP_CLIENT")->child(u"PORT_DATA_MAP")->append("PORT_DATA_ENTRY").append("PORT", port);
    Element &v6 = engine->child(u"DHCPV6_MAIN")->child(u"ENABLED_PORTS")->append("PORT");
    v6.append("PORT_NAME", port);
}

// A LINK from `device`'s `port` to another device's first port.
void addLink(Element &root, Element &device, const QString &port, Element &other, const QString &otherPort)
{
    Element *network = root.child(u"NETWORK");
    Element *links = network->child(u"LINKS") ? network->child(u"LINKS") : &network->append("LINKS");
    Element &link = links->append("LINK");
    link.append("TYPE", "eCopper");
    Element &cable = link.append("CABLE");
    cable.append("FROM", device.child(u"ENGINE")->textOf(u"SAVE_REF_ID"));
    cable.append("PORT", port);
    cable.append("TO", other.child(u"ENGINE")->textOf(u"SAVE_REF_ID"));
    cable.append("PORT", otherPort);
}

QStringList linkPorts(Element &root)
{
    QStringList out;
    if (Element *links = root.child(u"NETWORK")->child(u"LINKS"))
        for (Element *link : links->all(u"LINK"))
            for (Element *port : link->child(u"CABLE")->all(u"PORT"))
                out << port->text;
    return out;
}

// The removable slot of the model where `moduleId` is offered first.
int slotOffering(const QString &model, const QString &moduleId)
{
    const DeviceModel *m = findModel(model);
    for (int slot = 0; m && slot < m->slotCount(); ++slot)
        for (const ModuleSpec *module : offeredModulesFor(*m, slot))
            if (module->id == moduleId)
                return slot;
    return -1;
}

} // namespace

class TestPktClone : public QObject {
    Q_OBJECT
    PtTemplateLibrary m_library{{kShipped}};

    // A regenerated copy of a library template: [0] is the DEVICE, [1] its NODE.
    std::pair<std::unique_ptr<Element>, std::unique_ptr<Element>> cloneOf(const PtDeviceTemplate &tpl, PtIds &ids)
    {
        auto device = tpl.device->clone();
        auto node = tpl.node->clone();
        ptRegenerateDevice(*device, *node, ids);
        return {std::move(device), std::move(node)};
    }

private slots:
    void sameSeedSameValues()
    {
        PtIds a(42), b(42), c(43);
        const QString first = sequence(a);
        QCOMPARE(sequence(b), first);
        QVERIFY(sequence(c) != first);
        QVERIFY(PtIds::randomSeed() != PtIds::randomSeed());
    }

    void formats()
    {
        PtIds ids(7);
        for (int i = 0; i < 200; ++i) {
            const auto matches = [](const QString &pattern, const QString &value) {
                return QRegularExpression(pattern).match(value).hasMatch();
            };
            const QString ref = ids.saveRefId(), uuid = ids.uuid(), mac = ids.mac(), block = ids.macBlock();
            QVERIFY2(matches(R"(^save-ref-id:\d{1,20}$)", ref), qPrintable(ref));
            QVERIFY2(matches(R"(^\{[0-9a-f]{8}(-[0-9a-f]{4}){3}-[0-9a-f]{12}\}$)", uuid), qPrintable(uuid));
            QVERIFY2(matches(R"(^[0-9A-F]{4}\.[0-9A-F]{4}\.[0-9A-F]{4}$)", mac), qPrintable(mac));
            QVERIFY2(matches(R"(^[0-9A-F]{4}\.[0-9A-F]{4}\.[0-9A-F]{2}$)", block), qPrintable(block));
            const quint64 address = ids.memoryAddress().toULongLong();
            QVERIFY2(address >= 30000000000ULL && address < 34000000000ULL && address % 8 == 0, qPrintable(QString::number(address)));
            const QString serial = ids.serial("FTX1524EKVV-");
            QVERIFY2(matches(R"(^FTX\d{4}[0-9A-Z]{4}-$)", serial), qPrintable(serial));
            const QString plain = ids.serial("CAT1010U6VK");
            QVERIFY2(matches(R"(^CAT\d{4}[0-9A-Z]{4}$)", plain), qPrintable(plain));
            const QString duid = ids.hexGroups(4, '-', true);
            QVERIFY2(matches(R"(^([0-9A-F]{2}-){4}$)", duid), qPrintable(duid));
            QVERIFY2(matches(R"(^[0-9A-F]{2}(:[0-9A-F]{2}){2}$)", ids.hexGroups(3, ':', false)), "hexGroups(3, ':', false)");
            const qint64 iaid = ids.iaid().toLongLong();
            QVERIFY2(iaid > 0 && iaid < 0x80000000LL, qPrintable(QString::number(iaid)));
        }
        QCOMPARE(ids.serial(""), QString());
    }

    void derivedValues()
    {
        QCOMPARE(PtIds::linkLocal("00D0.9779.0DA6"), QString("FE80::2D0:97FF:FE79:DA6"));
        QCOMPARE(PtIds::linkLocal("0006.2A93.0C01"), QString("FE80::206:2AFF:FE93:C01"));
        QCOMPARE(PtIds::ptpClockId("00E0.A337.EB01"), QString("0x00:E0:A3:FF:FE:37:EB:00"));
    }

    void reserveAvoidsDocumentValues()
    {
        // A generator seeded like `fresh` whose first value would be the one the document holds.
        const auto reserved = [](const QString &inner) {
            QString error;
            const auto document = ptxml::parse(("<PACKETTRACER5><DEVICE>" + inner + "</DEVICE></PACKETTRACER5>").toUtf8(), &error);
            if (!document)
                qFatal("test document does not parse: %s", qPrintable(error));
            PtIds ids(5);
            ids.reserve(*document);
            return ids;
        };
        const QString ref = PtIds(5).saveRefId();
        QVERIFY(reserved("<SAVE_REF_ID>" + ref + "</SAVE_REF_ID>").saveRefId() != ref);
        const QString cableRef = PtIds(5).saveRefId();
        QVERIFY(reserved("<FROM>" + cableRef + "</FROM>").saveRefId() != cableRef);
        const QString address = PtIds(5).memoryAddress();
        QVERIFY(reserved("<DEV_ADDR>" + address + "</DEV_ADDR>").memoryAddress() != address);
        const QString uuid = PtIds(5).uuid();
        QVERIFY(reserved("<PHYSICAL>{a}," + uuid + "</PHYSICAL>").uuid() != uuid);
        const QString mac = PtIds(5).mac(); // a MAC's first five bytes are taken with it
        QVERIFY(reserved("<MACADDRESS>" + mac.left(12) + "FF</MACADDRESS>").mac().left(12) != mac.left(12));
        const QString block = PtIds(5).macBlock();
        QVERIFY(reserved("<BIA>" + block + "AB</BIA>").macBlock() != block);
        const QString serial = PtIds(5).serial("FTX1524EKVV-");
        QVERIFY(reserved("<SERIALNUMBER>" + serial + "</SERIALNUMBER>").serial("FTX1524EKVV-") != serial);
        const QString duid = PtIds(5).hexGroups(4, '-', true);
        QVERIFY(reserved("<PARTIAL_DUID>" + duid + "</PARTIAL_DUID>").hexGroups(4, '-', true) != duid);
        const QString iaid = PtIds(5).iaid();
        QVERIFY(reserved("<IAID>" + iaid + "</IAID>").iaid() != iaid);
        // and never hands out a value twice: 3000 blocks from 48 vendor prefixes and two random bytes
        // would repeat one about half the time
        PtIds ids(5);
        QSet<QString> seen;
        for (int i = 0; i < 3000; ++i) {
            const QString next = ids.macBlock();
            QVERIFY2(!seen.contains(next), qPrintable(next));
            seen.insert(next);
        }
    }

    void regeneratedDevicesShareNothing_data()
    {
        QTest::addColumn<QString>("type");
        QTest::addColumn<QString>("model");
        QTest::addColumn<bool>("switchClock"); // whether the template carries a switch's PTP clock id
        QTest::newRow("2911") << "Router" << "2911" << false;
        QTest::newRow("1941") << "Router" << "1941" << false;
        QTest::newRow("2960-24TT") << "Switch" << "2960-24TT" << false;
        QTest::newRow("IE-9320") << "MultiLayerSwitch" << "IE-9320" << true;
        QTest::newRow("PC-PT") << "Pc" << "PC-PT" << false;
        QTest::newRow("Server-PT") << "Server" << "Server-PT" << false;
        QTest::newRow("Laptop-PT") << "Laptop" << "Laptop-PT" << false;
    }
    void regeneratedDevicesShareNothing()
    {
        QFETCH(QString, type);
        QFETCH(QString, model);
        QFETCH(bool, switchClock);
        const auto tpl = m_library.deviceTemplate(type, model);
        QVERIFY(tpl);
        auto templateDevice = tpl->device->clone();
        auto templateNode = tpl->node->clone();
        const QSet<QString> original = uniqueValues(*templateDevice, *templateNode);
        QVERIFY(original.size() > 6);

        PtIds ids(1);
        auto [a, aNode] = cloneOf(*tpl, ids);
        auto [b, bNode] = cloneOf(*tpl, ids);
        const QSet<QString> first = uniqueValues(*a, *aNode), second = uniqueValues(*b, *bNode);
        QCOMPARE(common(first, second), QStringList());
        QCOMPARE(common(first, original), QStringList());
        QCOMPARE(common(second, original), QStringList());
        for (const auto &kind : {"ref:", "addr:", "mac:", "serial:", "uuid:"})
            QVERIFY2(std::any_of(first.begin(), first.end(), [&](const QString &v) { return v.startsWith(kind); }), kind);

        const QString physical = a->child(u"WORKSPACE")->textOf(u"PHYSICAL");
        QCOMPARE(physical.section(',', -1), aNode->textOf(u"UUID_STR"));
        QCOMPARE(physical.section(',', 0, -2), tpl->device->child(u"WORKSPACE")->textOf(u"PHYSICAL").section(',', 0, -2));

        int linkLocals = 0;
        for (Element *port : allNamed(*a, u"PORT")) {
            const QString mac = port->textOf(u"MACADDRESS");
            if (mac.isEmpty())
                continue;
            QCOMPARE(port->textOf(u"BIA"), mac);
            if (const Element *ll = port->child(u"IPV6_DEFAULT_LINK_LOCAL")) {
                QCOMPARE(ll->text, PtIds::linkLocal(mac));
                ++linkLocals;
            }
            if (!port->textOf(u"IPV6_LINK_LOCAL").isEmpty())
                QCOMPARE(port->textOf(u"IPV6_LINK_LOCAL"), PtIds::linkLocal(mac));
        }
        if (model != "2960-24TT") // the 2960's ports carry no link-locals
            QVERIFY(linkLocals > 0);

        const QString templateClock = tpl->device->find(u"PTP_CLOCK_ID") ? tpl->device->find(u"PTP_CLOCK_ID")->text : QString();
        QCOMPARE(!templateClock.isEmpty() && templateClock != kHostClockId, switchClock);
        if (switchClock)
            QCOMPARE(a->find(u"PTP_CLOCK_ID")->text, PtIds::ptpClockId(modulePorts(*a).front()->textOf(u"MACADDRESS")));
        else if (!templateClock.isNull())
            QCOMPARE(a->find(u"PTP_CLOCK_ID")->text, templateClock);
    }

    void licenseFollowsSerial_data()
    {
        QTest::addColumn<QString>("model");
        for (const char *model : {"1941", "2901", "2911", "2811"})
            QTest::newRow(model) << QString(model);
    }
    void licenseFollowsSerial()
    {
        QFETCH(QString, model);
        const auto tpl = m_library.deviceTemplate("Router", model);
        QVERIFY(tpl);
        const QString old = tpl->device->child(u"ENGINE")->textOf(u"SERIALNUMBER");
        QCOMPARE(licenseSerial(*tpl->device->child(u"ENGINE")), old);
        PtIds ids(3);
        auto [device, node] = cloneOf(*tpl, ids);
        const Element *engine = device->child(u"ENGINE");
        const QString serial = engine->textOf(u"SERIALNUMBER");
        QVERIFY(serial != old);
        QCOMPARE(serial.left(3), old.left(3));
        QCOMPARE(licenseSerial(*engine), serial);
    }

    // An embedded access point's BVI1 names its first port's MAC in its config (819HGW, 829).
    void configMacFollowsPort_data()
    {
        QTest::addColumn<QString>("model");
        for (const char *model : {"819HGW", "829"})
            QTest::newRow(model) << QString(model);
    }
    void configMacFollowsPort()
    {
        QFETCH(QString, model);
        const auto tpl = m_library.deviceTemplate("Router", model);
        QVERIFY(tpl);
        // " mac-address <mac>" lines of the embedded access point's running config
        const auto macLines = [](Element &device) {
            QStringList out;
            Element *ap = device.child(u"ENGINE")->child(u"EMBEDDED_AP")->child(u"ENGINE");
            for (const Element *line : ap->child(u"RUNNINGCONFIG")->all(u"LINE"))
                if (line->text.trimmed().startsWith(u"mac-address "))
                    out << line->text;
            return out;
        };
        // the access point's first port MAC, as Cisco writes it
        const auto firstMac = [](Element &device) {
            Element *ap = device.child(u"ENGINE")->child(u"EMBEDDED_AP")->child(u"ENGINE");
            for (Element *port : allNamed(*ap->child(u"MODULE"), u"PORT"))
                if (!port->textOf(u"MACADDRESS").isEmpty())
                    return port->textOf(u"MACADDRESS").toLower();
            return QString();
        };
        auto templateDevice = tpl->device->clone();
        const QString templateMac = firstMac(*templateDevice);
        QVERIFY(!templateMac.isEmpty());
        QCOMPARE(macLines(*templateDevice), QStringList({" mac-address " + templateMac}));

        PtIds ids(4);
        auto [device, node] = cloneOf(*tpl, ids);
        const QString mac = firstMac(*device);
        QVERIFY(mac != templateMac);
        QCOMPARE(macLines(*device), QStringList({" mac-address " + mac}));
    }

    void serialPortsTakeTheFirstEthernetMac()
    {
        const auto document = readPkt(kShipped + "/missing_devices.pkt");
        QVERIFY(document);
        Element *router = nullptr;
        for (Element *device : document->child(u"NETWORK")->child(u"DEVICES")->all(u"DEVICE"))
            if (device->child(u"ENGINE")->textOf(u"NAME") == "Router0")
                router = device;
        QVERIFY(router);
        QCOMPARE(router->child(u"ENGINE")->child(u"TYPE")->attribute(u"model"), QString("1941"));
        Element *node = nodeWithUuid(*document, router->child(u"WORKSPACE")->textOf(u"PHYSICAL").section(',', -1));
        QVERIFY(node);

        auto device = router->clone();
        auto nodeCopy = node->clone();
        PtIds ids(9);
        ids.reserve(*document);
        ptRegenerateDevice(*device, *nodeCopy, ids);

        QString gi00;
        QStringList serials;
        for (const PtPortRef &ref : ptPortNames(*device->child(u"ENGINE"))) {
            const QString mac = ref.port->textOf(u"MACADDRESS");
            if (ref.name == "GigabitEthernet0/0")
                gi00 = mac;
            if (ref.ptType == "eSerial" || ref.ptType == "eSmartSerial")
                serials << mac;
        }
        QVERIFY(!gi00.isEmpty());
        QVERIFY(gi00 != "00D0.58EC.D101"); // the template's GigabitEthernet0/0
        QCOMPARE(serials, QStringList({gi00, gi00}));
    }

    void clonesEveryModelConsistently()
    {
        int cloned = 0;
        for (const DeviceModel &model : deviceModels()) {
            if (!m_library.deviceTemplate(model.ptType, model.id))
                continue;
            const auto document = m_library.baseDocument();
            QVERIFY(document);
            Element &root = *document->root;
            const size_t devices = devicesOf(root)->all(u"DEVICE").size();
            const size_t racksBefore = racks(root).size();
            PtIds ids(11);
            PtTemplateCloner cloner(m_library, ids);
            const QString name = "N " + model.id;
            Element *device = cloner.addDevice(root, model.ptType, model.id, name);
            QVERIFY2(device, qPrintable(model.id));
            QCOMPARE(devicesOf(root)->all(u"DEVICE").back(), device);
            const size_t racksAdded = racks(root).size() - racksBefore;
            QCOMPARE(devicesOf(root)->all(u"DEVICE").size(), devices + 1 + racksAdded);
            QCOMPARE(engineName(*device), name);
            QCOMPARE(nodeName(root, *device), name);
            QCOMPARE(device->child(u"WORKSPACE")->child(u"LOGICAL")->textOf(u"DEVCLUSTERID"),
                     root.child(u"CLUSTERS")->child(u"ROOTCLUSTER")->textOf(u"CLUSTERID"));
            const QStringList problems = ptConsistencyProblems(root);
            QVERIFY2(problems.isEmpty(), qPrintable(model.id + ": " + problems.join("; ")));
            ++cloned;
        }
        QVERIFY2(cloned >= 20, qPrintable(QString::number(cloned)));
    }

    void noTemplateLeavesTheDocumentAlone()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        const QByteArray before = ptxml::write(*document->root);
        PtIds ids(12);
        PtTemplateCloner cloner(m_library, ids);
        QCOMPARE(cloner.addDevice(*document->root, "Router", "no-such-model", "Router0"), nullptr);
        QCOMPARE(ptxml::write(*document->root), before);
    }

    void stacksRackDevices()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        Element *rack = homeRack(root);
        QVERIFY(rack);
        PtIds ids(13);
        PtTemplateCloner cloner(m_library, ids);
        const QList<QPair<QString, QString>> models = {{"Router", "2911"}, {"Router", "1941"}, {"Switch", "2960-24TT"}};
        QList<int> xs;
        for (const auto &[type, model] : models) {
            Element *device = cloner.addDevice(root, type, model, model);
            QVERIFY(device);
            Element *node = nodeOf(root, *device);
            QCOMPARE(containerOf(node), rack);
            const Element *cpur = device->child(u"WORKSPACE")->child(u"PHYSICAL_CPUR");
            QCOMPARE(cpur->textOf(u"X"), node->textOf(u"X"));
            QCOMPARE(cpur->textOf(u"CONTAINER_ID"), rack->textOf(u"UUID_STR"));
            xs << node->textOf(u"X").toInt();
        }
        QCOMPARE(xs, QList<int>({4, 11, 18}));
        QVERIFY(ptConsistencyProblems(root).isEmpty());
    }

    // Packet Tracer's Network Devices.pkt hangs 16 devices on a rack's first power strip, in the slots
    // below it (X counts down from the rack's top), and puts the next strip in the slot below them
    // (rack 1: Power Distribution Device1 at X 90, 4 high, Y 0); on open it added a
    // strip itself to a NetSim rack with 21 devices on one strip (stop 5).
    void rackStripPowersAtMost16Devices()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        Element *home = homeRack(root);
        QVERIFY(home);
        PtIds ids(21);
        PtTemplateCloner cloner(m_library, ids);
        for (int i = 0; i < 16; ++i)
            QVERIFY(cloner.addDevice(root, "Switch", "2960-24TT", QString("Switch%1").arg(i)));
        const size_t before = devicesOf(root)->all(u"DEVICE").size();
        QCOMPARE(home->child(u"CHILDREN")->all(u"NODE").size(), size_t(17)); // the strip and 16 switches
        QCOMPARE(home->child(u"CHILDREN")->all(u"NODE").back()->textOf(u"X"), QString("64"));

        // the 17th device: first a new strip in the next free slot, then the device in the slot below it
        Element *device = cloner.addDevice(root, "Switch", "2960-24TT", "Switch16");
        QVERIFY(device);
        const std::vector<Element *> devices = devicesOf(root)->all(u"DEVICE");
        QCOMPARE(devices.size(), before + 2);
        QCOMPARE(devices.back(), device);
        Element *strip = devices[devices.size() - 2];
        QCOMPARE(engineName(*strip), QString("Power Distribution Device1"));
        QCOMPARE(strip->child(u"ENGINE")->child(u"TYPE")->attribute(u"model"), QString("Power Distribution Device"));
        Element *stripNode = nodeOf(root, *strip);
        QCOMPARE(containerOf(stripNode), home);
        QCOMPARE(stripNode->textOf(u"X"), QString("68"));
        QCOMPARE(stripNode->textOf(u"Y"), QString("0"));
        const Element *stripCpur = strip->child(u"WORKSPACE")->child(u"PHYSICAL_CPUR");
        QCOMPARE(stripCpur->textOf(u"X"), QString("68"));
        QCOMPARE(stripCpur->textOf(u"Y"), QString("0"));
        QCOMPARE(stripCpur->textOf(u"CONTAINER_ID"), home->textOf(u"UUID_STR"));
        QVERIFY(stripNode->textOf(u"UUID_STR") != m_library.rackTemplate()->pddNode->textOf(u"UUID_STR"));
        QCOMPARE(containerOf(nodeOf(root, *device)), home);
        QCOMPARE(nodeOf(root, *device)->textOf(u"X"), QString("72"));
        QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));

        // the next devices hang on the new strip
        Element *next = cloner.addDevice(root, "Switch", "2960-24TT", "Switch17");
        QVERIFY(next);
        QCOMPARE(devicesOf(root)->all(u"DEVICE").size(), before + 3);
        QCOMPARE(nodeOf(root, *next)->textOf(u"X"), QString("76"));
        problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));
    }

    // A strip that would not fit with the device sends both to a new rack, which has its own strip.
    void stripAndDeviceThatDoNotFitStartANewRack()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        Element *home = homeRack(root);
        PtIds ids(22);
        PtTemplateCloner cloner(m_library, ids);
        // 16 devices filling the home rack up to just below its top: the next one would fit alone,
        // but not with a strip below it
        const int capacity = m_library.rackCapacity();
        const int switchHeight = m_library.rackHeight("2960-24TT");
        const int stripHeight = m_library.rackHeight("Power Distribution Device");
        QCOMPARE(switchHeight, 4);
        QCOMPARE(stripHeight, 4);
        const int top = capacity - switchHeight - 1; // where the 17th device would go
        for (int i = 0; i < 16; ++i)
            QVERIFY(cloner.addDevice(root, "Switch", "2960-24TT", QString("Switch%1").arg(i)));
        // move the last one up so that the rack's top is `top`
        Element *last = home->child(u"CHILDREN")->all(u"NODE").back();
        last->setChildText("X", QString::number(top - switchHeight));
        Element *device = cloner.addDevice(root, "Switch", "2960-24TT", "Switch16");
        QVERIFY(device);
        Element *rack = containerOf(nodeOf(root, *device));
        QVERIFY(rack != home);
        QCOMPARE(nodeOf(root, *device)->textOf(u"X"), QString::number(stripHeight));
        int strips = 0;
        for (Element *node : home->child(u"CHILDREN")->all(u"NODE"))
            strips += node->textOf(u"NAME").startsWith("Power Distribution Device");
        QCOMPARE(strips, 1);
        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));
    }

    void fullRackStartsANewOne()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        Element *home = homeRack(root);
        PtIds ids(14);
        PtTemplateCloner cloner(m_library, ids);
        Element *device = nullptr;
        int lastX = -1;
        for (int i = 0; i < 60; ++i) {
            device = cloner.addDevice(root, "Switch", "2960-24TT", QString("Switch%1").arg(i));
            QVERIFY(device);
            if (containerOf(nodeOf(root, *device)) != home)
                break;
            lastX = nodeOf(root, *device)->textOf(u"X").toInt();
        }
        Element *rack = containerOf(nodeOf(root, *device));
        QVERIFY(rack != home);
        const int capacity = m_library.rackCapacity();
        QVERIFY2(lastX + 4 <= capacity && lastX + 8 > capacity, qPrintable(QString::number(lastX)));

        // the new rack follows the full one in the same parent
        QCOMPARE(rack->textOf(u"TYPE"), QString("4"));
        QCOMPARE(rack->parent, home->parent);
        QCOMPARE(home->parent->indexOf(rack), home->parent->indexOf(home) + 1);
        int rackNodes = 0;
        for (Element *node : home->parent->all(u"NODE"))
            rackNodes += node->textOf(u"TYPE") == "4";
        QCOMPARE(rackNodes, 2);

        // holding a new Power Distribution Device at 0 (the top) and the switch in the slot below it (Device1 is the full
        // rack's second strip)
        const std::vector<Element *> held = rack->child(u"CHILDREN")->all(u"NODE");
        QCOMPARE(held.size(), size_t(2));
        QCOMPARE(held[0]->textOf(u"NAME"), QString("Power Distribution Device2"));
        QCOMPARE(held[0]->textOf(u"X"), QString("0"));
        QCOMPARE(held[1], nodeOf(root, *device));
        QCOMPARE(held[1]->textOf(u"X"), QString("4"));
        const std::vector<Element *> devices = devicesOf(root)->all(u"DEVICE");
        Element *pdd = devices[devices.size() - 2];
        QCOMPARE(engineName(*pdd), QString("Power Distribution Device2"));
        QCOMPARE(nodeOf(root, *pdd), held[0]);
        QVERIFY(held[0]->textOf(u"UUID_STR") != m_library.rackTemplate()->pddNode->textOf(u"UUID_STR"));
        QVERIFY(rack->textOf(u"UUID_STR") != m_library.rackTemplate()->rack->textOf(u"UUID_STR"));
        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));

        // the next one goes in the next free slot of the new rack
        Element *next = cloner.addDevice(root, "Switch", "2960-24TT", "Next");
        QCOMPARE(containerOf(nodeOf(root, *next)), rack);
        QCOMPARE(nodeOf(root, *next)->textOf(u"X"), QString("8"));
    }

    void hostsGoInTheOfficeRow()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(15);
        PtTemplateCloner cloner(m_library, ids);
        const QList<QPair<QString, QString>> models = {{"Pc", "PC-PT"}, {"Laptop", "Laptop-PT"}, {"Pc", "PC-PT"}};
        std::vector<Element *> added;
        QList<QPair<QString, QString>> places;
        for (const auto &[type, model] : models) {
            Element *device = cloner.addDevice(root, type, model, QString("Host%1").arg(added.size()));
            QVERIFY(device);
            added.push_back(device);
            Element *node = nodeOf(root, *device);
            QCOMPARE(containerOf(node)->textOf(u"NAME"), QString("Corporate Office"));
            places << qMakePair(node->textOf(u"X"), node->textOf(u"Y"));
            const Element *cpur = device->child(u"WORKSPACE")->child(u"PHYSICAL_CPUR");
            QCOMPARE(cpur->textOf(u"X"), node->textOf(u"X"));
            QCOMPARE(cpur->textOf(u"Y"), node->textOf(u"Y"));
            // directly in an office: X_PN, Y_PN = NODE position / 2000 (research §3.3)
            QCOMPARE(cpur->textOf(u"X_PN").toDouble(), node->textOf(u"X").toDouble() / 2000);
            QCOMPARE(cpur->textOf(u"Y_PN").toDouble(), node->textOf(u"Y").toDouble() / 2000);
        }
        QCOMPARE(places, (QList<QPair<QString, QString>>{{"337", "341"}, {"445", "341"}, {"553", "341"}}));
        QVERIFY(ptConsistencyProblems(root).isEmpty());

        Element *second = nodeOf(root, *added[1]);
        second->parent->remove(second);
        devicesOf(root)->remove(added[1]);
        Element *next = cloner.addDevice(root, "Pc", "PC-PT", "Next");
        QCOMPARE(nodeOf(root, *next)->textOf(u"X"), QString("445"));
        QCOMPARE(nodeOf(root, *next)->textOf(u"Y"), QString("341"));
        QCOMPARE(containerOf(nodeOf(root, *next)), containerOf(nodeOf(root, *added[0])));
    }

    // A device the library keeps directly in a city (CGR1240) does not pull hosts out of the office.
    void hostsIgnoreDevicesInOtherPlaces()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(18);
        PtTemplateCloner cloner(m_library, ids);
        Element *cgr = cloner.addDevice(root, "Router", "CGR1240", "Outdoor");
        QVERIFY(cgr);
        QCOMPARE(containerOf(nodeOf(root, *cgr))->textOf(u"NAME"), QString("Home City"));
        Element *pc = cloner.addDevice(root, "Pc", "PC-PT", "PC0");
        QVERIFY(pc);
        Element *node = nodeOf(root, *pc);
        QCOMPARE(containerOf(node)->textOf(u"NAME"), QString("Corporate Office"));
        QCOMPARE(node->textOf(u"X"), QString("337"));
        QCOMPARE(node->textOf(u"Y"), QString("341"));
        QVERIFY(ptConsistencyProblems(root).isEmpty());
    }

    // The user placed hosts in Packet Tracer inside the office's large left room (next to the Main
    // Wiring Closet's room). Its interior in office pixels (gGeoViewBuilding.png, 3444x2157), measured
    // from the image: x 297-812, y 300-881. A host's 45x37 icon is drawn centred on its NODE.
    void hostsAreDrawnInsideTheLeftRoom()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(19);
        PtTemplateCloner cloner(m_library, ids);
        for (int i = 0; i < 12; ++i) {
            const QString name = QString("PC%1").arg(i);
            Element *device = cloner.addDevice(root, "Pc", "PC-PT", name);
            QVERIFY2(device, qPrintable(name));
            const Element *node = nodeOf(root, *device);
            QCOMPARE(containerOf(node)->textOf(u"NAME"), QString("Corporate Office"));
            const double x = node->textOf(u"X").toDouble(), y = node->textOf(u"Y").toDouble();
            QVERIFY2(x - 22.5 >= 297 && x + 22.5 <= 812, qPrintable(name + " X " + node->textOf(u"X")));
            QVERIFY2(y - 18.5 >= 300 && y + 18.5 <= 881, qPrintable(name + " Y " + node->textOf(u"Y")));
        }
        QVERIFY(ptConsistencyProblems(root).isEmpty());
    }

    void ownContainerDevices()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        const auto tpl = m_library.deviceTemplate("MultiLayerSwitch", "IE-3400");
        QVERIFY(tpl);
        PtIds ids(16);
        PtTemplateCloner cloner(m_library, ids);
        Element *device = cloner.addDevice(root, "MultiLayerSwitch", "IE-3400", "Industrial0");
        QVERIFY(device);
        Element *node = nodeOf(root, *device);
        Element *container = containerOf(node);
        QCOMPARE(container->textOf(u"TYPE"), tpl->container->textOf(u"TYPE"));
        QCOMPARE(container->textOf(u"NAME"), tpl->container->textOf(u"NAME"));
        QVERIFY(container->textOf(u"UUID_STR") != tpl->container->textOf(u"UUID_STR"));
        QCOMPARE(container->textOf(u"X"), QString("0"));
        QCOMPARE(container->textOf(u"Y"), QString("0"));
        QCOMPARE(container->child(u"CHILDREN")->all(u"NODE"), std::vector<Element *>({node}));
        // its item follows the device's new NODE, at the template's spot (0, 0)
        const std::vector<Element *> items = allNamed(*container->child(u"ICP_ITEMS"), u"ICP_ITEM");
        QCOMPARE(items.size(), size_t(1));
        QCOMPARE(items[0]->textOf(u"PO_UUID"), node->textOf(u"UUID_STR"));
        QCOMPARE(items[0]->textOf(u"ID"), node->textOf(u"UUID_STR"));
        QCOMPARE(items[0]->textOf(u"X_Y"), QString("0_0"));
        const Element *cpur = device->child(u"WORKSPACE")->child(u"PHYSICAL_CPUR");
        QCOMPARE(cpur->textOf(u"ICP_CONTAINER_SCENE_X"), QString("0"));
        QCOMPARE(cpur->textOf(u"ICP_CONTAINER_SCENE_Y"), QString("0"));
        // the NODE's ICP_CSX/ICP_CSY (what Packet Tracer reads on opening) agree: (0, 0)
        QCOMPARE(node->textOf(u"ICP_CSX"), QString("0"));
        QCOMPARE(node->textOf(u"ICP_CSY"), QString("0"));
        // in a parent with the template container's parent's name
        QCOMPARE(containerOf(container)->textOf(u"NAME"), containerOf(tpl->container)->textOf(u"NAME"));
        // a panel re-created from the template keeps the document's clock
        const Element *panelClock = containerOf(container)->child(u"ENVIRONMENT");
        QVERIFY(panelClock);
        QCOMPARE(panelClock->textOf(u"TIME_IN_SECONDS"),
                 containerOf(containerOf(container))->child(u"ENVIRONMENT")->textOf(u"TIME_IN_SECONDS"));
        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));
    }

    // Further devices of an own-container model share the panel's cabinet, as Packet Tracer's
    // icp-demo-1.pka keeps 4 IR1101 in one cabinet, each at its own spot (normalised cabinet
    // coordinates). They go side by side from the top left, each one's left edge at the previous one's
    // right edge, where the user put the second IE-3400 in Packet Tracer (X 0.154005, Y 0.0006).
    // Each spot is in three places that agree, as in Packet Tracer's own files: the item's X_Y, the
    // device's ICP_CONTAINER_SCENE_X/Y and its NODE's ICP_CSX/ICP_CSY (the one Packet Tracer reads).
    void ownContainerDevicesShareOneCabinet()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(20);
        PtTemplateCloner cloner(m_library, ids);
        std::vector<Element *> nodes;
        for (const QString name : {"Industrial0", "Industrial1", "Industrial2"}) {
            Element *device = cloner.addDevice(root, "MultiLayerSwitch", "IE-3400", name);
            QVERIFY(device);
            nodes.push_back(nodeOf(root, *device));
        }
        Element *cabinet = containerOf(nodes[0]);
        QCOMPARE(containerOf(nodes[1]), cabinet);
        QCOMPARE(containerOf(nodes[2]), cabinet);
        QCOMPARE(cabinet->child(u"CHILDREN")->all(u"NODE"), nodes);
        int cabinets = 0;
        for (Element *n : containerOf(cabinet)->child(u"CHILDREN")->all(u"NODE"))
            cabinets += n->textOf(u"TYPE") == cabinet->textOf(u"TYPE");
        QCOMPARE(cabinets, 1);

        // one item per device, naming its NODE, at the device's scene spot
        const std::vector<Element *> items = allNamed(*cabinet->child(u"ICP_ITEMS"), u"ICP_ITEM");
        QCOMPARE(items.size(), size_t(3));
        const QStringList spots = {"0_0", "0.154_0", "0.308_0"};
        for (size_t i = 0; i < nodes.size(); ++i) {
            const QString uuid = nodes[i]->textOf(u"UUID_STR");
            QCOMPARE(items[i]->textOf(u"PO_UUID"), uuid);
            QCOMPARE(items[i]->textOf(u"ID"), uuid);
            QCOMPARE(items[i]->textOf(u"TYPE"), items[0]->textOf(u"TYPE"));
            QCOMPARE(items[i]->textOf(u"MOUNT_X_Y"), items[0]->textOf(u"MOUNT_X_Y"));
            QCOMPARE(items[i]->textOf(u"X_Y"), spots[int(i)]);
            Element *device = nullptr;
            for (Element *d : devicesOf(root)->all(u"DEVICE"))
                if (d->child(u"WORKSPACE")->textOf(u"PHYSICAL").endsWith(uuid))
                    device = d;
            QVERIFY(device);
            const Element *cpur = device->child(u"WORKSPACE")->child(u"PHYSICAL_CPUR");
            QCOMPARE(cpur->textOf(u"ICP_CONTAINER_SCENE_X") + "_" + cpur->textOf(u"ICP_CONTAINER_SCENE_Y"), spots[int(i)]);
            QCOMPARE(cpur->textOf(u"CONTAINER_ID"), cabinet->textOf(u"UUID_STR"));
            QCOMPARE(nodes[i]->textOf(u"ICP_CSX") + "_" + nodes[i]->textOf(u"ICP_CSY"), spots[int(i)]);
        }
        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));

        // a freed spot is taken again
        Element *second = nullptr;
        for (Element *d : devicesOf(root)->all(u"DEVICE"))
            if (engineName(*d) == "Industrial1")
                second = d;
        QVERIFY(second);
        cabinet->child(u"ICP_ITEMS")->remove(items[1]);
        nodes[1]->parent->remove(nodes[1]);
        devicesOf(root)->remove(second);
        Element *next = cloner.addDevice(root, "MultiLayerSwitch", "IE-3400", "Next");
        QVERIFY(next);
        QCOMPARE(containerOf(nodeOf(root, *next)), cabinet);
        QCOMPARE(next->child(u"WORKSPACE")->child(u"PHYSICAL_CPUR")->textOf(u"ICP_CONTAINER_SCENE_X"), QString("0.154"));
        QCOMPARE(next->child(u"WORKSPACE")->child(u"PHYSICAL_CPUR")->textOf(u"ICP_CONTAINER_SCENE_Y"), QString("0"));
        QCOMPARE(nodeOf(root, *next)->textOf(u"ICP_CSX"), QString("0.154"));
        QCOMPARE(nodeOf(root, *next)->textOf(u"ICP_CSY"), QString("0"));
    }

    // A device Packet Tracer (or the user) placed keeps its place; the next one goes to the first spot
    // of the packing that overlaps no device: here flush right of a second IE-3400 the user moved to
    // X 0.1540049545829892, Y 0.0006049822064056413 (Packet Tracer's re-save, stop 5 re-check 2).
    void ownContainerFreeSpotAvoidsPlacedDevices()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(22);
        PtTemplateCloner cloner(m_library, ids);
        Element *first = cloner.addDevice(root, "MultiLayerSwitch", "IE-3400", "Industrial0");
        Element *second = cloner.addDevice(root, "MultiLayerSwitch", "IE-3400", "Industrial1");
        QVERIFY(first && second);
        Element *cabinet = containerOf(nodeOf(root, *first));
        const std::vector<Element *> items = allNamed(*cabinet->child(u"ICP_ITEMS"), u"ICP_ITEM");
        QCOMPARE(items.size(), size_t(2));
        items[1]->setChildText("X_Y", "0.1540049545829892_0.0006049822064056413");
        nodeOf(root, *second)->setChildText("ICP_CSX", "0.154005");
        nodeOf(root, *second)->setChildText("ICP_CSY", "0.000604982");
        Element *next = cloner.addDevice(root, "MultiLayerSwitch", "IE-3400", "Next");
        QVERIFY(next);
        QCOMPARE(containerOf(nodeOf(root, *next)), cabinet);
        QCOMPARE(nodeOf(root, *next)->textOf(u"ICP_CSX") + "_" + nodeOf(root, *next)->textOf(u"ICP_CSY"),
                 QString("0.308005_0.000604982"));

        // one moved away leaves its spot free again
        items[1]->setChildText("X_Y", "0.5_0.5");
        Element *again = cloner.addDevice(root, "MultiLayerSwitch", "IE-3400", "Again");
        QVERIFY(again);
        QCOMPARE(nodeOf(root, *again)->textOf(u"ICP_CSX") + "_" + nodeOf(root, *again)->textOf(u"ICP_CSY"), QString("0.154_0"));
    }

    // A cabinet is packed in rows: 6 IE-3400 side by side (0.154 wide each; a 7th would end at 1.078),
    // the next row directly below at Y + 0.138 (an IE-3400's height), 7 rows (to 0.966). The 43rd
    // device gets a cabinet of its own in the same panel.
    void ownContainerPacksRowsUntilFull()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(21);
        PtTemplateCloner cloner(m_library, ids);
        std::vector<Element *> nodes;
        for (int i = 0; i < 43; ++i) {
            Element *device = cloner.addDevice(root, "MultiLayerSwitch", "IE-3400", QString("Industrial%1").arg(i));
            QVERIFY(device);
            nodes.push_back(nodeOf(root, *device));
        }
        Element *cabinet = containerOf(nodes[0]);
        QStringList spots, expected;
        const QStringList xs = {"0", "0.154", "0.308", "0.462", "0.616", "0.77"};
        const QStringList ys = {"0", "0.138", "0.276", "0.414", "0.552", "0.69", "0.828"};
        for (const QString &y : ys)
            for (const QString &x : xs)
                expected << x + "_" + y;
        for (int i = 0; i < 42; ++i) {
            QCOMPARE(containerOf(nodes[size_t(i)]), cabinet);
            spots << nodes[size_t(i)]->textOf(u"ICP_CSX") + "_" + nodes[size_t(i)]->textOf(u"ICP_CSY");
        }
        QCOMPARE(spots, expected);
        Element *own = containerOf(nodes[42]);
        QVERIFY(own != cabinet);
        QCOMPARE(own->textOf(u"TYPE"), cabinet->textOf(u"TYPE"));
        QCOMPARE(containerOf(own), containerOf(cabinet));
        QCOMPARE(nodes[42]->textOf(u"ICP_CSX") + "_" + nodes[42]->textOf(u"ICP_CSY"), QString("0_0"));
        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));
    }

    void coordSettingsComeFromASibling()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(17);
        PtTemplateCloner cloner(m_library, ids);
        Element *first = cloner.addDevice(root, "Router", "2911", "First");
        QVERIFY(first);
        Element *coords = first->child(u"ENGINE")->child(u"COORD_SETTINGS");
        QVERIFY(coords);
        coords->setChildText("X_COORD", "1111.5"); // so a copy of the template's would differ
        Element *second = cloner.addDevice(root, "Router", "2911", "Second");
        QVERIFY(second);
        QCOMPARE(ptxml::write(*second->child(u"ENGINE")->child(u"COORD_SETTINGS")), ptxml::write(*coords));
    }

    // ---- PtModuleSwapper ----

    // The names, blocks, MACs and port state Packet Tracer gave freshly fitted cards in
    // missing_devices.pkt and 1841.pkt (research §7.2, §8).
    void fitsCardsWithPacketTracerNames_data()
    {
        QTest::addColumn<QString>("model");
        QTest::addColumn<int>("slot");
        QTest::addColumn<QString>("module");
        QTest::addColumn<QStringList>("names");
        QTest::newRow("1941 HWIC-1GE-SFP") << "1941" << 0 << "HWIC-1GE-SFP" << QStringList{"GigabitEthernet0/0/0"};
        QTest::newRow("1941 HWIC-2T") << "1941" << 1 << "HWIC-2T" << QStringList{"Serial0/1/0", "Serial0/1/1"};
        QTest::newRow("2911 HWIC-1GE-SFP") << "2911" << 2 << "HWIC-1GE-SFP" << QStringList{"GigabitEthernet0/2/0"};
        QTest::newRow("2911 HWIC-2T") << "2911" << 3 << "HWIC-2T" << QStringList{"Serial0/3/0", "Serial0/3/1"};
        QTest::newRow("ISR4331 NIM-2T") << "ISR4331" << 2 << "NIM-2T" << QStringList{"Serial0/1/0", "Serial0/1/1"};
        QTest::newRow("1841 WIC-2T") << "1841" << 0 << "WIC-2T" << QStringList{"Serial0/0/0", "Serial0/0/1"};
        QTest::newRow("1841 WIC-1T") << "1841" << 1 << "WIC-1T" << QStringList{"Serial0/1/0"};
    }
    void fitsCardsWithPacketTracerNames()
    {
        QFETCH(QString, model);
        QFETCH(int, slot);
        QFETCH(QString, module);
        QFETCH(QStringList, names);
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(5);
        PtTemplateCloner cloner(m_library, ids);
        Element *device = cloner.addDevice(root, "Router", model, "R");
        QVERIFY(device);
        const QString ethernet = firstBuiltInEthernetMac(*device);
        QVERIFY(!ethernet.isEmpty());

        PtModuleSwapper swapper(&m_library, ids);
        QVERIFY(swapper.swap(root, *device, slot, module));
        QCOMPARE(ptFittedModules(*device->child(u"ENGINE"))[size_t(slot)], module);
        QCOMPARE(slotPortNames(*device, slot), names);
        for (const QString &name : names) {
            const PtPortRef ref = portNamed(*device, name);
            const bool serial = ref.ptType == "eSerial" || ref.ptType == "eSmartSerial";
            const QStringList block = serial ? QStringList{" no ip address", " clock rate 2000000", " shutdown"}
                                             : QStringList{" no ip address", " shutdown"};
            QCOMPARE(configBlock(*device->child(u"ENGINE"), "interface " + name), std::optional<QStringList>(block));
            QCOMPARE(ref.port->textOf(u"POWER"), QString("false"));
            for (const char *field : {"IP", "SUBNET"})
                QCOMPARE(ref.port->textOf(QString::fromLatin1(field)), QString());
            QCOMPARE(ref.port->textOf(u"UP_METHOD"), QString("5")); // as on Packet Tracer's own fitted cards
            if (serial) {
                QCOMPARE(ref.port->textOf(u"MACADDRESS"), ethernet);
                QCOMPARE(ref.port->textOf(u"CLOCKRATEFLAG"), QString("true"));
            } else {
                QVERIFY(ref.port->textOf(u"MACADDRESS") != m_library.moduleTemplate(module)->child(u"PORT")->textOf(u"MACADDRESS"));
            }
            QCOMPARE(ref.port->textOf(u"BIA"), ref.port->textOf(u"MACADDRESS"));
        }
        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));
    }

    // PT8200 ports come up powered (its built-in ports are), so the card's do too, with no shutdown.
    void freshCardPowerFollowsTheModel()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(5);
        PtTemplateCloner cloner(m_library, ids);
        Element *device = cloner.addDevice(root, "Router", "PT8200", "R");
        QVERIFY(device);
        const int slot = slotOffering("PT8200", "NIM-2T");
        QVERIFY(slot >= 0);
        PtModuleSwapper swapper(&m_library, ids);
        QVERIFY(swapper.swap(root, *device, slot, "NIM-2T"));
        const QStringList names = slotPortNames(*device, slot);
        QCOMPARE(names.size(), 2);
        for (const QString &name : names) {
            QVERIFY2(!name.isEmpty(), "unnamed port");
            QCOMPARE(portNamed(*device, name).port->textOf(u"POWER"), QString("true"));
            // UNVERIFIED (design §6) for cards that come up powered: Packet Tracer stop 4 checks it.
            QCOMPARE(configBlock(*device->child(u"ENGINE"), "interface " + name),
                     std::optional<QStringList>(QStringList{" no ip address", " clock rate 2000000"}));
        }
        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));
    }

    void removingACardRemovesItsTraces()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(5);
        PtTemplateCloner cloner(m_library, ids);
        Element *device = cloner.addDevice(root, "Router", "2911", "R");
        Element *other = cloner.addDevice(root, "Router", "2911", "Other");
        QVERIFY(device && other);
        PtModuleSwapper swapper(&m_library, ids);
        QVERIFY(swapper.swap(root, *device, 2, "HWIC-1GE-SFP"));
        Element *engine = device->child(u"ENGINE");
        QStringList portOrder;
        for (const PtPortRef &ref : ptPortNames(*engine))
            portOrder << ref.name;
        insertInterfaceBlocks(*engine->child(u"RUNNINGCONFIG"),
                              {{"interface GigabitEthernet0/2/0.10", {" encapsulation dot1Q 10"}}}, portOrder);
        QCOMPARE(linesNaming(*engine, "GigabitEthernet0/2/0"),
                 QStringList({"interface GigabitEthernet0/2/0", "interface GigabitEthernet0/2/0.10"}));
        addLink(root, *device, "GigabitEthernet0/2/0", *other, "GigabitEthernet0/0");
        addLink(root, *device, "GigabitEthernet0/1", *other, "GigabitEthernet0/1");
        addLink(root, *other, "GigabitEthernet0/2", *device, "GigabitEthernet0/0");
        const auto copy = root.clone();

        QVERIFY(swapper.swap(root, *device, 2, ""));
        const Element *slot = ptRemovableSlots(*engine)[2];
        QCOMPARE(slot->textOf(u"TYPE"), QString("eInterfaceCard"));
        QCOMPARE(slot->child(u"MODULE"), nullptr);
        QCOMPARE(linesNaming(*engine, "GigabitEthernet0/2/0"), QStringList());
        QCOMPARE(linkPorts(root), QStringList({"GigabitEthernet0/1", "GigabitEthernet0/1", "GigabitEthernet0/2", "GigabitEthernet0/0"}));
        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));

        // Emptying a slot needs no library.
        Element *copied = nullptr;
        for (Element *candidate : devicesOf(*copy)->all(u"DEVICE"))
            if (engineName(*candidate) == "R")
                copied = candidate;
        QVERIFY(copied);
        PtIds otherIds(5);
        PtModuleSwapper bare(nullptr, otherIds);
        QVERIFY(bare.swap(*copy, *copied, 2, ""));
        QCOMPARE(ptxml::write(*copy), ptxml::write(root));
    }

    void hostCardSwapRenamesDhcpEntries()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(5);
        PtTemplateCloner cloner(m_library, ids);
        PtModuleSwapper swapper(&m_library, ids);

        // Laptop-PT's wireless card, as Packet Tracer holds it for a DHCP client (missing_devices.pkt).
        Element *laptop = cloner.addDevice(root, "Laptop", "Laptop-PT", "Laptop");
        QVERIFY(laptop);
        QCOMPARE(slotPortNames(*laptop, 0), QStringList({"FastEthernet0"}));
        addDhcpEntries(*laptop, "FastEthernet0");
        const QString wiredMac = portNamed(*laptop, "FastEthernet0").port->textOf(u"MACADDRESS");
        QVERIFY(swapper.swap(root, *laptop, 0, "PT-LAPTOP-NM-1W"));
        QCOMPARE(slotPortNames(*laptop, 0), QStringList({"Wireless0"}));
        QCOMPARE(dhcpPortNames(*laptop), QStringList({"DHCP_CLIENT=Wireless0", "DHCPV6_MAIN=Wireless0"}));
        QVERIFY(!QString::fromUtf8(ptxml::write(*laptop)).contains("169.254."));
        const Element *wireless = portNamed(*laptop, "Wireless0").port;
        QVERIFY(wireless->textOf(u"MACADDRESS") != wiredMac);
        QVERIFY(wireless->textOf(u"MACADDRESS") != m_library.moduleTemplate("PT-LAPTOP-NM-1W")->child(u"PORT")->textOf(u"MACADDRESS"));
        QCOMPARE(wireless->textOf(u"POWER"), QString("true"));

        Element *pc = cloner.addDevice(root, "Pc", "PC-PT", "PC");
        QVERIFY(pc);
        addDhcpEntries(*pc, "FastEthernet0");
        QVERIFY(swapper.swap(root, *pc, 0, "PT-HOST-NM-1CGE"));
        QCOMPARE(slotPortNames(*pc, 0), QStringList({"GigabitEthernet0"}));
        QCOMPARE(dhcpPortNames(*pc), QStringList({"DHCP_CLIENT=GigabitEthernet0", "DHCPV6_MAIN=GigabitEthernet0"}));

        Element *server = cloner.addDevice(root, "Server", "Server-PT", "Server");
        QVERIFY(server);
        const QStringList before = dhcpPortNames(*server);
        QVERIFY(before.contains("DHCP_SERVERS=FastEthernet0"));
        QVERIFY(before.contains("NDV6=FastEthernet0"));
        QVERIFY(swapper.swap(root, *server, 0, "PT-HOST-NM-1CGE"));
        QStringList expected = before;
        expected.replaceInStrings("=FastEthernet0", "=GigabitEthernet0");
        QCOMPARE(dhcpPortNames(*server), expected);

        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));
    }

    // A card taken out takes its port's device-level settings with it: a file naming a port the
    // device does not have fails the consistency check.
    void emptyingASlotDropsItsPortSettings()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(5);
        PtTemplateCloner cloner(m_library, ids);
        PtModuleSwapper swapper(&m_library, ids);
        Element *server = cloner.addDevice(root, "Server", "Server-PT", "Server");
        QVERIFY(server);
        QVERIFY(swapper.swap(root, *server, 1, "PT-HOST-NM-1CGE"));
        const QStringList second = slotPortNames(*server, 1);
        QCOMPARE(second.size(), qsizetype(1));
        const QStringList before = dhcpPortNames(*server);
        QVERIFY(!before.isEmpty());
        // Packet Tracer keeps these per port: the second card's, as the first card's are.
        Element *engine = server->child(u"ENGINE");
        for (const char *entry : {"ASSOCIATED_PORT", "PORT_DATA_PAIR"}) {
            std::vector<Element *> found;
            collectNamed(*engine, QString::fromLatin1(entry), found);
            QVERIFY(!found.empty());
            Element &list = *found.front()->parent;
            Element &copy = list.insert(int(list.children.size()), found.front()->clone());
            copy.setChildText(copy.child(u"NAME") ? "NAME" : "PORT_NAME", second[0]);
        }
        addDhcpEntries(*server, second[0]);
        QCOMPARE(dhcpPortNames(*server).filter("=" + second[0]).size(), qsizetype(4));
        QVERIFY(ptConsistencyProblems(root).isEmpty());

        PtModuleSwapper emptying(nullptr, ids);
        QVERIFY(emptying.swap(root, *server, 1, ""));
        QCOMPARE(slotPortNames(*server, 1), QStringList());
        QCOMPARE(dhcpPortNames(*server), before);
        const QStringList problems = ptConsistencyProblems(root);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join("; ")));
    }

    void nestedSlotsStayEmpty()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(5);
        PtTemplateCloner cloner(m_library, ids);
        Element *device = cloner.addDevice(root, "Router", "1941", "R");
        QVERIFY(device);
        PtModuleSwapper swapper(&m_library, ids);
        QVERIFY(swapper.swap(root, *device, 0, "HWIC-1GE-SFP"));
        const Element *card = ptRemovableSlots(*device->child(u"ENGINE"))[0]->child(u"MODULE");
        QVERIFY(card);
        const std::vector<Element *> nested = card->all(u"SLOT");
        QCOMPARE(nested.size(), size_t(1));
        QCOMPARE(nested[0]->textOf(u"TYPE"), QString("eSfpModule"));
        QCOMPARE(nested[0]->child(u"MODULE"), nullptr);
    }

    void noLibraryCopyChangesNothing()
    {
        const auto document = m_library.baseDocument();
        QVERIFY(document);
        Element &root = *document->root;
        PtIds ids(5);
        PtTemplateCloner cloner(m_library, ids);
        Element *device = cloner.addDevice(root, "Router", "1941", "R");
        QVERIFY(device);
        PtModuleSwapper swapper(&m_library, ids);
        QVERIFY(swapper.swap(root, *device, 1, "HWIC-2T"));
        const auto before = root.clone();
        QVERIFY(!swapper.swap(root, *device, 1, "NM-4A/S"));
        QCOMPARE(ptxml::diff(*before, root), QStringList());
        // A module needs the library: without one, nothing changes either.
        PtModuleSwapper bare(nullptr, ids);
        QVERIFY(!bare.swap(root, *device, 1, "HWIC-1GE-SFP"));
        QCOMPARE(ptxml::diff(*before, root), QStringList());
    }
};

QTEST_APPLESS_MAIN(TestPktClone)
#include "tst_pktclone.moc"
