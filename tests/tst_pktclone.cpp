#include "core/pktclone.h"
#include "core/pktfile.h"
#include "core/pktlibrary.h"
#include "core/pktports.h"
#include "core/ptxml.h"

#include <QFile>
#include <QRegularExpression>
#include <QSet>
#include <QtTest>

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
};

QTEST_APPLESS_MAIN(TestPktClone)
#include "tst_pktclone.moc"
