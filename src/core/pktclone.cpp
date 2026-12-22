#include "core/pktclone.h"

#include "core/catalog.h"
#include "core/pktexport.h"
#include "core/pktlibrary.h"
#include "core/pktports.h"

#include <QHash>
#include <QPoint>
#include <QPointF>
#include <QRectF>
#include <QRegularExpression>
#include <QSet>
#include <QUuid>

#include <algorithm>
#include <iterator>
#include <optional>

namespace sim {

using ptxml::Element;

namespace {

// The vendor prefixes of the MACs seen in Packet Tracer files (research §2).
const quint32 kOuis[] = {
    0x00000C, 0x000142, 0x000143, 0x000163, 0x000164, 0x000196, 0x000197, 0x0001C7, 0x0001C9,
    0x000216, 0x000217, 0x00024A, 0x0003E4, 0x00049A, 0x00055E, 0x00062A, 0x0007EC, 0x00097C,
    0x000A41, 0x000AF3, 0x000BBE, 0x000C85, 0x000CCF, 0x000DBD, 0x001011, 0x0030A3, 0x0030F2,
    0x00400B, 0x00500F, 0x00602F, 0x00603E, 0x006047, 0x00605C, 0x006070, 0x00900C, 0x009021,
    0x00902B, 0x00D058, 0x00D097, 0x00D0BA, 0x00D0BC, 0x00D0D3, 0x00D0FF, 0x00E08F, 0x00E0A3,
    0x00E0B0, 0x00E0F7, 0x00E0F9,
};

// What hosts hold in PTP_CLOCK_ID (research §3.1); only switches carry one of their own.
const QString kHostClockId = QStringLiteral("0xff:FF:FF:FF:FE:FF:FF:F0");

QString hex2(uint byte)
{
    return QString::number(byte & 0xFF, 16).toUpper().rightJustified(2, '0');
}

// The six bytes of "00D0.9779.0DA6"; empty if it is not a MAC.
QList<uint> macBytes(const QString &mac)
{
    QString digits = mac;
    digits.remove('.');
    bool ok = digits.size() == 12;
    QList<uint> bytes;
    for (int i = 0; ok && i < 12; i += 2)
        bytes << digits.mid(i, 2).toUInt(&ok, 16);
    return ok ? bytes : QList<uint>();
}

// A memory address: DEV_ADDR, MEM_ADDR or a cable's *_MEM_ADDR (decimal, unlike BUILD_IN_ADDR).
bool isMemoryAddress(const Element &e)
{
    if (!e.name.endsWith(u"_ADDR") || e.name == u"BUILD_IN_ADDR" || e.text.trimmed().isEmpty())
        return false;
    for (const QChar c : e.text.trimmed())
        if (!c.isDigit())
            return false;
    return true;
}

bool isSerialPort(const Element &port)
{
    const QString type = port.textOf(u"TYPE");
    return type == u"eSerial" || type == u"eSmartSerial";
}

// A port's MAC and the fields derived from it (research §2): BIA is the MAC, the link-locals its EUI-64.
// IPV6_LINK_LOCAL is set only where the template holds one (hosts); routers leave it empty.
void setPortMac(Element &port, const QString &mac)
{
    port.setChildText("MACADDRESS", mac);
    if (Element *bia = port.child(u"BIA"))
        bia->text = mac;
    if (Element *linkLocal = port.child(u"IPV6_DEFAULT_LINK_LOCAL"))
        linkLocal->text = PtIds::linkLocal(mac);
    if (Element *linkLocal = port.child(u"IPV6_LINK_LOCAL"); linkLocal && !linkLocal->text.trimmed().isEmpty())
        linkLocal->text = PtIds::linkLocal(mac);
}

// One ENGINE's own ports and the ENGINEs nested in it (an embedded server or access point), which
// get their own turn.
struct EngineParts {
    std::vector<Element *> modulePorts; // PORTs with a MAC inside MODULEs, document order
    std::vector<Element *> loosePorts;  // PORTs with a MAC elsewhere (Bluetooth, management, WLC)
    std::vector<Element *> nested;
};

void collect(Element &e, EngineParts &parts)
{
    for (const auto &child : e.children) {
        Element &c = *child;
        if (c.name == u"ENGINE") {
            parts.nested.push_back(&c);
            continue;
        }
        if (c.name == u"PORT" && !c.textOf(u"MACADDRESS").isEmpty())
            (e.name == u"MODULE" ? parts.modulePorts : parts.loosePorts).push_back(&c);
        collect(c, parts);
    }
}

// The non-empty elements at `path` below `e` (every match where a step names several siblings).
void at(Element &e, const QStringList &path, int step, std::vector<Element *> &out)
{
    if (step == path.size()) {
        if (!e.text.trimmed().isEmpty())
            out.push_back(&e);
        return;
    }
    for (Element *next : e.all(path[step]))
        at(*next, path, step + 1, out);
}
std::vector<Element *> at(Element &e, const char *path)
{
    std::vector<Element *> out;
    at(e, QString::fromLatin1(path).split(u'/'), 0, out);
    return out;
}

// Gives every RUNNINGCONFIG and STARTUPCONFIG line of the engine that matches `line` the text
// `rewrite` makes of the match (unchanged when it returns a null string).
void rewriteConfigLines(Element &engine, const QRegularExpression &line,
                        const std::function<QString(const QRegularExpressionMatch &)> &rewrite)
{
    for (const char *config : {"RUNNINGCONFIG", "STARTUPCONFIG"}) {
        Element *lines = engine.child(QString::fromLatin1(config));
        if (!lines)
            continue;
        for (Element *e : lines->all(u"LINE")) {
            const QRegularExpressionMatch match = line.match(e->text);
            if (!match.hasMatch())
                continue;
            const QString text = rewrite(match);
            if (!text.isNull())
                e->text = text;
        }
    }
}

void rewriteLicenseLines(Element &engine, const QString &serial)
{
    static const QRegularExpression udi(R"(^(\s*license udi pid \S+ sn )\S+(\s*)$)");
    rewriteConfigLines(engine, udi, [&](const QRegularExpressionMatch &m) { return m.captured(1) + serial + m.captured(2); });
}

// UNVERIFIED (design §3): an embedded access point's `interface BVI1` holds ` mac-address <its first
// port MAC>` in Cisco's lower-case form (819HGW, 829 templates); the line follows the port's new MAC.
void rewriteMacLines(Element &engine, const QHash<QString, QString> &newMacs)
{
    static const QRegularExpression macLine(R"(^(\s*mac-address )([0-9A-Fa-f]{4}\.[0-9A-Fa-f]{4}\.[0-9A-Fa-f]{4})(\s*)$)");
    rewriteConfigLines(engine, macLine, [&](const QRegularExpressionMatch &m) {
        const QString mac = newMacs.value(m.captured(2).toUpper());
        return mac.isEmpty() ? QString() : m.captured(1) + mac.toLower() + m.captured(3);
    });
}

// The MACs of one MODULE's non-serial ports (design §3, research §2): two or more are one block (a new
// 5-byte base, then 01, 02, … in document order); a single port gets a full MAC.
void giveModuleMacs(const std::vector<Element *> &ports, PtIds &ids)
{
    const QString block = ports.size() >= 2 ? ids.macBlock() : QString();
    for (size_t i = 0; i < ports.size(); ++i)
        setPortMac(*ports[i], block.isEmpty() ? ids.mac() : block + hex2(uint(i + 1)));
}

// The base of a device's port addresses, which its serial ports take: the first non-serial port's MAC
// in the built-in module (else the first non-serial port's); "" without one.
QString firstEthernetMac(const std::vector<Element *> &modulePorts)
{
    const Element *first = nullptr;
    for (const Element *port : modulePorts) {
        if (isSerialPort(*port))
            continue;
        if (port->parent->textOf(u"TYPE").startsWith(u"eNonRemovable"))
            return port->textOf(u"MACADDRESS");
        if (!first)
            first = port;
    }
    return first ? first->textOf(u"MACADDRESS") : QString();
}

// Serial ports take `base`, else one new MAC they share.
void giveSerialMacs(const std::vector<Element *> &ports, QString base, PtIds &ids)
{
    for (Element *port : ports) {
        if (!isSerialPort(*port))
            continue;
        if (base.isEmpty())
            base = ids.mac();
        setPortMac(*port, base);
    }
}

// MAC rules (design §3, research §2): MACs per MODULE (giveModuleMacs); serial ports take the
// device's first Ethernet MAC (firstEthernetMac). Returns that MAC.
QString regenerateModulePorts(const EngineParts &parts, PtIds &ids)
{
    std::vector<Element *> modules; // in the order their first port appears
    QHash<Element *, std::vector<Element *>> portsOf;
    for (Element *port : parts.modulePorts) {
        if (isSerialPort(*port))
            continue;
        auto &ports = portsOf[port->parent];
        if (ports.empty())
            modules.push_back(port->parent);
        ports.push_back(port);
    }
    for (Element *module : modules)
        giveModuleMacs(portsOf[module], ids);
    const QString base = firstEthernetMac(parts.modulePorts);
    giveSerialMacs(parts.modulePorts, base, ids);
    return base;
}

// A field the template leaves empty stays empty.
void regenerateEngine(Element &engine, PtIds &ids)
{
    EngineParts parts;
    collect(engine, parts);
    std::vector<QString> oldMacs; // per port: module ports, then loose ports
    for (const auto *ports : {&parts.modulePorts, &parts.loosePorts})
        for (Element *port : *ports)
            oldMacs.push_back(port->textOf(u"MACADDRESS").toUpper());

    for (Element *ref : at(engine, "SAVE_REF_ID"))
        ref->text = ids.saveRefId();
    for (Element *serial : at(engine, "SERIALNUMBER")) {
        serial->text = ids.serial(serial->text.trimmed());
        rewriteLicenseLines(engine, serial->text);
    }

    const QString base = regenerateModulePorts(parts, ids);

    QString oldBuiltIn, newBuiltIn;
    for (Element *address : at(engine, "BUILD_IN_ADDR")) {
        oldBuiltIn = address->text.trimmed();
        newBuiltIn = address->text = ids.mac();
    }
    // The management interface of a wireless LAN controller has the device's built-in MAC in every
    // template; any other port outside the modules (Bluetooth, WLC interfaces) gets one of its own.
    for (Element *port : parts.loosePorts) {
        const bool builtIn = !oldBuiltIn.isEmpty() && port->textOf(u"MACADDRESS") == oldBuiltIn;
        setPortMac(*port, builtIn ? newBuiltIn : ids.mac());
    }
    QHash<QString, QString> newMacs; // old MAC (upper case) -> new; the first port in document order wins
    size_t i = 0;
    for (const auto *ports : {&parts.modulePorts, &parts.loosePorts})
        for (Element *port : *ports)
            if (const QString &old = oldMacs[i++]; !newMacs.contains(old))
                newMacs.insert(old, port->textOf(u"MACADDRESS"));
    rewriteMacLines(engine, newMacs);

    for (Element *clock : at(engine, "PTP_PROCESS/PTP_CLOCK_ID"))
        if (clock->text.trimmed() != kHostClockId)
            clock->text = PtIds::ptpClockId(base.isEmpty() ? ids.mac() : base);
    for (Element *duid : at(engine, "DHCPV6_MAIN/PARTIAL_DUID"))
        duid->text = ids.hexGroups(4, '-', true);
    for (Element *iaid : at(engine, "DHCPV6_MAIN/ENABLED_PORTS/PORT/DHCPV6_CLIENT/IAID"))
        iaid->text = ids.iaid();
    for (Element *beacon : at(engine, "BLUETOOTH_MANAGER/BEACON_UUID"))
        beacon->text = ids.uuid();

    for (Element *nested : parts.nested)
        regenerateEngine(*nested, ids);
}

void collectNamed(Element &e, QStringView name, std::vector<Element *> &out)
{
    for (const auto &child : e.children) {
        if (child->name == name)
            out.push_back(child.get());
        collectNamed(*child, name, out);
    }
}

} // namespace

PtIds::PtIds(quint64 seed)
{
    const quint32 words[2] = {quint32(seed), quint32(seed >> 32)};
    m_random = QRandomGenerator(words);
}

quint64 PtIds::randomSeed()
{
    return QRandomGenerator::system()->generate64();
}

void PtIds::reserve(const Element &root)
{
    static const QRegularExpression refs(R"(save-ref-id:\d+)");
    static const QRegularExpression uuids(R"(\{[0-9A-Fa-f]{8}(?:-[0-9A-Fa-f]{4}){3}-[0-9A-Fa-f]{12}\})");
    static const QRegularExpression macs(R"(\b([0-9A-Fa-f]{4}\.[0-9A-Fa-f]{4}\.[0-9A-Fa-f]{2})[0-9A-Fa-f]{2}\b)");
    const auto scan = [&](const QString &text) {
        if (text.contains(u"save-ref-id:"))
            for (const QRegularExpressionMatch &m : refs.globalMatch(text))
                m_used.insert(m.captured());
        if (text.contains(u'{'))
            for (const QRegularExpressionMatch &m : uuids.globalMatch(text))
                m_used.insert(m.captured().toLower());
        if (text.contains(u'.'))
            for (const QRegularExpressionMatch &m : macs.globalMatch(text))
                m_macPrefixes.insert(m.captured(1).toUpper());
    };
    scan(root.text);
    for (const auto &attribute : root.attributes)
        scan(attribute.second);
    const QString value = root.text.trimmed();
    if (!value.isEmpty()
        && (root.name == u"SERIALNUMBER" || root.name == u"PARTIAL_DUID" || root.name == u"IAID" || isMemoryAddress(root)))
        m_used.insert(value);
    for (const auto &child : root.children)
        reserve(*child);
}

QString PtIds::fresh(const std::function<QString()> &make)
{
    QString value;
    do
        value = make();
    while (m_used.contains(value));
    m_used.insert(value);
    return value;
}

QString PtIds::freshMacPrefix()
{
    QString prefix;
    do {
        const quint32 oui = kOuis[m_random.bounded(quint32(std::size(kOuis)))];
        const quint32 rest = m_random.bounded(0x10000u);
        prefix = hex2(oui >> 16) + hex2(oui >> 8) + '.' + hex2(oui) + hex2(rest >> 8) + '.' + hex2(rest);
    } while (m_macPrefixes.contains(prefix));
    m_macPrefixes.insert(prefix);
    return prefix;
}

QString PtIds::saveRefId()
{
    return fresh([this] { return "save-ref-id:" + QString::number(m_random.generate64()); });
}

QString PtIds::memoryAddress()
{
    // UNVERIFIED (design §3): the range and alignment are those of every address in the library files.
    return fresh([this] { return QString::number((30000000000ULL / 8 + m_random.bounded(quint64(500000000))) * 8); });
}

QString PtIds::uuid()
{
    return fresh([this] {
        QByteArray bytes(16, '\0');
        for (int i = 0; i < 16; i += 4) {
            const quint32 word = m_random.generate();
            for (int k = 0; k < 4; ++k)
                bytes[i + k] = char(word >> (8 * k));
        }
        bytes[6] = char((bytes[6] & 0x0F) | 0x40); // version 4, as Packet Tracer's own UUID_STRs
        bytes[8] = char((bytes[8] & 0x3F) | 0x80);
        return QUuid::fromRfc4122(bytes).toString(QUuid::WithBraces);
    });
}

QString PtIds::mac()
{
    return freshMacPrefix() + hex2(m_random.bounded(0x100u));
}

QString PtIds::macBlock()
{
    return freshMacPrefix();
}

QString PtIds::serial(const QString &templateSerial)
{
    if (templateSerial.isEmpty())
        return {};
    static const QString alphanumerics = QStringLiteral("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    const QString prefix = templateSerial.left(3);
    const bool dash = templateSerial.endsWith(u'-');
    return fresh([&] {
        QString value = prefix;
        for (int i = 0; i < 4; ++i)
            value += QChar(u'0' + m_random.bounded(10u));
        for (int i = 0; i < 4; ++i)
            value += alphanumerics.at(int(m_random.bounded(quint32(alphanumerics.size()))));
        return dash ? value + u'-' : value;
    });
}

QString PtIds::hexGroups(int bytes, QChar separator, bool trailing)
{
    return fresh([&] {
        QStringList groups;
        for (int i = 0; i < bytes; ++i)
            groups << hex2(m_random.bounded(0x100u));
        return groups.join(separator) + (trailing ? QString(separator) : QString());
    });
}

QString PtIds::iaid()
{
    // UNVERIFIED (design §3): every IAID in the library files is below 2^31.
    return fresh([this] { return QString::number(m_random.bounded(1u, 0x80000000u)); });
}

QString PtIds::linkLocal(const QString &mac)
{
    const QList<uint> b = macBytes(mac);
    if (b.isEmpty())
        return {};
    const uint groups[4] = {((b[0] ^ 0x02) << 8) | b[1], (b[2] << 8) | 0xFF, 0xFE00 | b[3], (b[4] << 8) | b[5]};
    QStringList out;
    for (const uint g : groups)
        out << QString::number(g, 16).toUpper();
    return "FE80::" + out.join(':');
}

QString PtIds::ptpClockId(const QString &mac)
{
    const QList<uint> b = macBytes(mac);
    if (b.isEmpty())
        return {};
    return QString("0x%1:%2:%3:FF:FE:%4:%5:00").arg(hex2(b[0]), hex2(b[1]), hex2(b[2]), hex2(b[3]), hex2(b[4]));
}

void ptRegenerateDevice(Element &device, Element &node, PtIds &ids)
{
    // UNVERIFIED (design §3): the timestamps, CUSTOM_VARS, LICENSE_MANAGER, FILE_MANAGER and
    // SIG_IPSPROCESS are copied unchanged; whether Packet Tracer recomputes them is not known.
    if (Element *engine = device.child(u"ENGINE"))
        regenerateEngine(*engine, ids);

    std::vector<Element *> fields;
    for (const char *name : {"DEV_ADDR", "MEM_ADDR", "ORIGINAL_DEVICE_UUID"})
        collectNamed(device, QString::fromLatin1(name), fields);
    for (Element *field : fields) {
        if (field->text.trimmed().isEmpty())
            continue;
        field->text = field->name == u"ORIGINAL_DEVICE_UUID" ? ids.uuid() : ids.memoryAddress();
    }

    // The NODE's uuid is the last entry of WORKSPACE/PHYSICAL; the rest of the path is placement.
    const QString uuid = ids.uuid();
    node.setChildText("UUID_STR", uuid);
    if (Element *workspace = device.child(u"WORKSPACE")) {
        if (Element *physical = workspace->child(u"PHYSICAL"); physical && !physical->text.trimmed().isEmpty()) {
            QStringList path = physical->text.trimmed().split(u',');
            path.last() = uuid;
            physical->text = path.join(u',');
        }
    }
}

// ---- PtTemplateCloner ----

namespace {

constexpr int kRackType = 4;
constexpr int kDeviceType = 6;
// Desk devices in an office fill a grid in the office's large left room (next to the Main Wiring
// Closet's room), where the user placed hosts in Packet Tracer: the first at (337, 341), 108 apart.
// Packet Tracer's own row (X = 86·n, Y = 215, research §8) lies above the rooms, in the open lot.
// Office X/Y are pixels of art/Background/gGeoViewBuilding.png (3444×2157); the left room's interior,
// measured on that image as the run of floor grey (245) between its walls, is x 297-812, y 300-881.
constexpr int kDeskFirstX = 337;
constexpr int kDeskFirstY = 341;
constexpr int kDeskStep = 108;
constexpr int kLeftRoomRight = 812;
// Packet Tracer draws a host's 45×37 icon centred on its NODE.
constexpr double kHostIconHalfWidth = 22.5;
// Spots per row whose icon stays inside the left room: 337, 445, 553, 661, 769.
constexpr int kDeskColumns = int((kLeftRoomRight - kHostIconHalfWidth - kDeskFirstX) / kDeskStep) + 1;
// X_PN and Y_PN of a device directly in an office: its position / 2000 (research §3.3).
constexpr double kOfficeScale = 2000;

int nodeType(const Element &node)
{
    bool isNumber = false;
    const int type = node.textOf(u"TYPE").toInt(&isNumber);
    return isNumber ? type : -1;
}

// The NODEs directly in `e`: the workspace's own, or those in a NODE's CHILDREN.
std::vector<Element *> nodesIn(const Element &e)
{
    const Element *list = e.name == u"NODE" ? e.child(u"CHILDREN") : &e;
    return list ? list->all(u"NODE") : std::vector<Element *>();
}

// Where NODEs in `e` go: the workspace itself, or a NODE's CHILDREN.
Element &nodeList(Element &e)
{
    if (e.name != u"NODE")
        return e;
    if (Element *children = e.child(u"CHILDREN"))
        return *children;
    return e.append("CHILDREN");
}

// The NODE whose CHILDREN hold `node`; null when the workspace holds it.
Element *holderOf(const Element &node)
{
    Element *list = node.parent;
    Element *holder = list && list->name == u"CHILDREN" ? list->parent : nullptr;
    return holder && holder->name == u"NODE" ? holder : nullptr;
}

// The NODEs from the workspace down to `node`, both ends included; empty for the workspace.
std::vector<const Element *> ancestry(const Element &node)
{
    std::vector<const Element *> out;
    for (const Element *at = node.name == u"NODE" ? &node : nullptr; at; at = holderOf(*at))
        out.insert(out.begin(), at);
    return out;
}

QStringList uuidPath(const Element &node)
{
    QStringList out;
    for (const Element *step : ancestry(node))
        out << step->textOf(u"UUID_STR");
    return out;
}

QString modelOf(const Element &device)
{
    const Element *engine = device.child(u"ENGINE");
    const Element *type = engine ? engine->child(u"TYPE") : nullptr;
    return type ? type->attribute(u"model") : QString();
}

QString physicalOf(const Element &device)
{
    const Element *workspace = device.child(u"WORKSPACE");
    return workspace ? workspace->textOf(u"PHYSICAL") : QString();
}

// Every DEVICE by its NODE's uuid (the last entry of WORKSPACE/PHYSICAL).
QHash<QString, Element *> devicesByNode(const Element &devices)
{
    QHash<QString, Element *> out;
    for (Element *device : devices.all(u"DEVICE"))
        if (const QString physical = physicalOf(*device); !physical.isEmpty())
            out.insert(physical.section(',', -1).trimmed(), device);
    return out;
}

// Every NODE below the workspace, in document order.
std::vector<Element *> allNodes(Element &workspace)
{
    std::vector<Element *> out;
    collectNamed(workspace, u"NODE", out);
    return out;
}

bool holdsDevice(const Element &node, const QHash<QString, Element *> &byNode)
{
    const auto nodes = nodesIn(node);
    return std::any_of(nodes.begin(), nodes.end(), [&](const Element *n) { return byNode.contains(n->textOf(u"UUID_STR")); });
}

// The last rack in document order that holds a device; null if none does.
Element *lastUsedRack(Element &workspace, const QHash<QString, Element *> &byNode)
{
    Element *found = nullptr;
    for (Element *node : allNodes(workspace))
        if (nodeType(*node) == kRackType && holdsDevice(*node, byNode))
            found = node;
    return found;
}

// The container of the first desk device in document order: a device in an office (ptContainerKind)
// of the same NODE TYPE as the template's container, so a device kept directly in a city does not
// pull hosts out of the office.
// UNVERIFIED (design §4): which office when the document's desk devices are in several.
Element *deskContainer(Element &workspace, const QHash<QString, Element *> &byNode, const Element *templateContainer)
{
    const int type = templateContainer ? nodeType(*templateContainer) : -1;
    for (Element *node : allNodes(workspace)) {
        Element *holder = byNode.contains(node->textOf(u"UUID_STR")) ? holderOf(*node) : nullptr;
        if (holder && ptContainerKind(holder) == PtContainerKind::Office && nodeType(*holder) == type)
            return holder;
    }
    return nullptr;
}

// A rack's X counts slots from the rack's top down: X 0 is the top slot on screen, a higher X sits
// lower. The X right below the device with the highest X in `rack`: its X plus its height; 0 for an
// empty rack.
int nextRackX(const Element &rack, const QHash<QString, Element *> &byNode, PtTemplateLibrary &library)
{
    int top = -1, height = 0;
    for (const Element *node : nodesIn(rack)) {
        const Element *device = byNode.value(node->textOf(u"UUID_STR"));
        const int x = node->textOf(u"X").toInt();
        const int h = library.rackHeight(device ? modelOf(*device) : QString());
        if (x > top) {
            top = x;
            height = h;
        } else if (x == top) {
            height = std::max(height, h);
        }
    }
    return top < 0 ? 0 : top + height;
}

// UNVERIFIED (design §4): the most devices one rack power strip powers. Packet Tracer's own
// Network Devices.pkt hangs 16 devices on rack 1's first strip, in the slots below it, and puts the
// next strip in the slot right below them (Power Distribution Device1 at X 90, Y 0); on open, Packet
// Tracer added a strip itself to a NetSim rack with 21 devices on one strip (stop 5). That file's
// rack 2 holds 17 devices on one strip, so the exact limit is not proven.
constexpr int kDevicesPerStrip = 16;
constexpr auto kStripModel = u"Power Distribution Device";

// How many devices hang on the rack's last power strip: those in the slots below its Power Distribution
// Device with the highest X (a higher X than the strip's); all of the rack's devices when it has none.
int devicesOnLastStrip(const Element &rack, const QHash<QString, Element *> &byNode)
{
    int stripX = -1;
    QList<int> deviceXs;
    for (const Element *node : nodesIn(rack)) {
        const Element *device = byNode.value(node->textOf(u"UUID_STR"));
        if (!device)
            continue;
        const int x = node->textOf(u"X").toInt();
        if (modelOf(*device) == kStripModel)
            stripX = std::max(stripX, x);
        else
            deviceXs << x;
    }
    return int(std::count_if(deviceXs.begin(), deviceXs.end(), [&](int x) { return x > stripX; }));
}

// The first spot of the desk grid that no NODE in `container` sits on. Rows of kDeskColumns spots,
// 108 apart: the left room holds 5 rows (Y 341-773); further rows continue down the same columns
// (through the corridor and the lower left rooms), inside the office drawing up to Y 1961.
QPoint firstFreeDeskSpot(const Element &container)
{
    QSet<QPair<double, double>> taken;
    for (const Element *node : nodesIn(container))
        taken.insert({node->textOf(u"X").toDouble(), node->textOf(u"Y").toDouble()});
    for (int i = 0;; ++i) {
        const QPoint spot(kDeskFirstX + kDeskStep * (i % kDeskColumns), kDeskFirstY + kDeskStep * (i / kDeskColumns));
        if (!taken.contains({double(spot.x()), double(spot.y())}))
            return spot;
    }
}

void removeNodes(Element &e)
{
    Element &list = nodeList(e);
    for (Element *node : list.all(u"NODE"))
        list.remove(node);
}

// Gives every NODE in `top` a new uuid. Industrial control panel items follow their NODE (`moved`
// maps further old uuids to new ones); items naming a NODE that was not copied are dropped.
void renewUuids(Element &top, PtIds &ids, QHash<QString, QString> moved)
{
    std::vector<Element *> nodes{&top};
    collectNamed(top, u"NODE", nodes);
    for (Element *node : nodes) {
        const QString uuid = ids.uuid();
        moved.insert(node->textOf(u"UUID_STR"), uuid);
        node->setChildText("UUID_STR", uuid);
    }
    std::vector<Element *> items;
    collectNamed(top, u"ICP_ITEM", items);
    for (Element *item : items) {
        if (!moved.contains(item->textOf(u"PO_UUID"))) {
            item->parent->remove(item);
            continue;
        }
        for (const auto *field : {u"PO_UUID", u"ID"})
            if (Element *e = item->child(field); e && moved.contains(e->text.trimmed()))
                e->text = moved.value(e->text.trimmed());
    }
}

// The document NODE at the name path (NAMEs from the workspace down) of the template's NODE
// `templateNode`; the workspace for null. A step the document lacks is re-created from the
// template: a copy of that NODE with new uuids, without the NODEs in it that hold devices.
// UNVERIFIED (design §4): Packet Tracer's blank document has no industrial control panel; the
// library files show one created around the first device that needs it, as copied here. Its clock
// (ENVIRONMENT/TIME_IN_SECONDS) is the document's: every place in a library file shows the same.
Element &nodeAtNamePath(Element &workspace, const Element *templateNode, PtIds &ids)
{
    Element *at = &workspace;
    if (!templateNode)
        return *at;
    for (const Element *step : ancestry(*templateNode)) {
        const QString name = step->textOf(u"NAME");
        Element *next = nullptr;
        for (Element *node : nodesIn(*at))
            if (node->textOf(u"NAME") == name) {
                next = node;
                break;
            }
        if (!next) {
            auto copy = step->clone();
            Element &list = nodeList(*copy);
            for (Element *node : list.all(u"NODE")) {
                std::vector<Element *> below{node};
                collectNamed(*node, u"NODE", below);
                if (std::any_of(below.begin(), below.end(), [](const Element *n) { return nodeType(*n) == kDeviceType; }))
                    list.remove(node);
            }
            renewUuids(*copy, ids, {});
            if (const Element *clock = at->child(u"ENVIRONMENT")) {
                std::vector<Element *> environments;
                collectNamed(*copy, u"ENVIRONMENT", environments);
                for (Element *environment : environments)
                    if (Element *time = environment->child(u"TIME_IN_SECONDS"))
                        time->text = clock->textOf(u"TIME_IN_SECONDS");
            }
            Element &into = nodeList(*at);
            next = &into.insert(int(into.children.size()), std::move(copy));
        }
        at = next;
    }
    return *at;
}

// A free "Power Distribution Device<n>", n counting from 0.
QString freePddName(const Element &devices)
{
    QSet<QString> names;
    for (const Element *device : devices.all(u"DEVICE"))
        if (const Element *engine = device->child(u"ENGINE"))
            names.insert(engine->textOf(u"NAME"));
    for (int n = 0;; ++n)
        if (const QString name = QString("Power Distribution Device%1").arg(n); !names.contains(name))
            return name;
}

// Names the cloned device, points its place at `container`, and adds the DEVICE to `devices` and its
// NODE to `container`. `x` and `y` set the NODE's position (empty: the template's).
Element &put(Element &root, Element &devices, Element &container, std::unique_ptr<Element> device,
             std::unique_ptr<Element> node, const QString &name, const QString &x, const QString &y)
{
    Element *engine = device->child(u"ENGINE");
    if (engine)
        engine->setChildText("NAME", name);
    node->setChildText("NAME", name);

    const QStringList containerPath = uuidPath(container);
    const QString containerId = containerPath.isEmpty() ? QString() : containerPath.last();
    // A sibling's COORD_SETTINGS: every device in a container shares them (research §3.3).
    if (Element *mine = engine ? engine->child(u"COORD_SETTINGS") : nullptr; mine && !containerId.isEmpty()) {
        const std::vector<Element *> list = devices.all(u"DEVICE");
        for (auto it = list.rbegin(); it != list.rend(); ++it) {
            const QStringList physical = physicalOf(**it).split(',');
            const Element *theirs = (*it)->child(u"ENGINE") ? (*it)->child(u"ENGINE")->child(u"COORD_SETTINGS") : nullptr;
            if (physical.size() >= 2 && physical[physical.size() - 2].trimmed() == containerId && theirs) {
                const int index = engine->indexOf(mine);
                engine->remove(mine);
                engine->insert(index, theirs->clone());
                break;
            }
        }
    }

    if (!x.isEmpty())
        node->setChildText("X", x);
    if (!y.isEmpty())
        node->setChildText("Y", y);
    Element *workspace = device->child(u"WORKSPACE");
    if (workspace) {
        workspace->setChildText("PHYSICAL", (containerPath + QStringList{node->textOf(u"UUID_STR")}).join(','));
        if (Element *cpur = workspace->child(u"PHYSICAL_CPUR")) {
            // As Packet Tracer writes it: the container's own path when it is a place (NODE TYPE 0
            // to 3), its parent's for a rack, table or cabinet.
            const bool place = nodeType(container) <= 3;
            if (Element *parentPath = cpur->child(u"PARENT_PATH"))
                parentPath->text = (place ? containerPath : containerPath.mid(0, containerPath.size() - 1)).join(',');
            if (Element *containerElement = cpur->child(u"CONTAINER_ID"))
                containerElement->text = containerId;
            if (Element *cx = cpur->child(u"X"); cx && !x.isEmpty())
                cx->text = x;
            if (Element *cy = cpur->child(u"Y"); cy && !y.isEmpty())
                cy->text = y;
            // X_PN, Y_PN (research §3.3): directly in an office the position / 2000. In a rack or a
            // cabinet they follow the logical position, which the clone keeps, so the template's stay.
            if (place && container.name == u"NODE") {
                if (Element *xpn = cpur->child(u"X_PN"))
                    xpn->text = QString::number(node->textOf(u"X").toDouble() / kOfficeScale);
                if (Element *ypn = cpur->child(u"Y_PN"))
                    ypn->text = QString::number(node->textOf(u"Y").toDouble() / kOfficeScale);
            }
        }
        const Element *clusters = root.child(u"CLUSTERS");
        const Element *rootCluster = clusters ? clusters->child(u"ROOTCLUSTER") : nullptr;
        Element *logical = workspace->child(u"LOGICAL");
        if (rootCluster && logical && logical->child(u"DEVCLUSTERID"))
            logical->setChildText("DEVCLUSTERID", rootCluster->textOf(u"CLUSTERID"));
    }

    Element &list = nodeList(container);
    list.insert(int(list.children.size()), std::move(node));
    return devices.insert(int(devices.children.size()), std::move(device));
}

// A new Power Distribution Device in `rack` at `x` (`y` empty: the template's), copied from the
// library's second rack.
void addStrip(Element &root, Element &devices, Element &rack, const PtRackTemplate &tpl, PtIds &ids,
              const QString &x, const QString &y)
{
    auto pdd = tpl.pddDevice->clone();
    auto pddNode = tpl.pddNode->clone();
    ptRegenerateDevice(*pdd, *pddNode, ids);
    put(root, devices, rack, std::move(pdd), std::move(pddNode), freePddName(devices), x, y);
}

// A new rack after the full one in the same parent, copied from the library's second rack, with a
// new Power Distribution Device at X 0 (design §4). Returns the new rack.
Element &addRack(Element &root, Element &devices, Element &full, const PtRackTemplate &tpl, PtIds &ids)
{
    auto rack = tpl.rack->clone();
    removeNodes(*rack);
    renewUuids(*rack, ids, {});
    Element &added = full.parent->insert(full.parent->indexOf(&full) + 1, std::move(rack));
    addStrip(root, devices, added, tpl, ids, "0", QString());
    return added;
}

// A copy of the template's own container (an industrial control panel's cabinet) in `parent` at
// (0, 0), with new uuids, holding nothing yet; its items follow the device's new NODE.
Element &addOwnContainer(Element &parent, const Element &container, const QString &templateNode, const QString &newNode, PtIds &ids)
{
    auto copy = container.clone();
    removeNodes(*copy);
    renewUuids(*copy, ids, {{templateNode, newNode}});
    copy->setChildText("X", "0");
    copy->setChildText("Y", "0");
    Element &list = nodeList(parent);
    return list.insert(int(list.children.size()), std::move(copy));
}

// The size of an own-container device in its cabinet, as fractions of the cabinet's width and height
// (the unit of ICP_CSX/ICP_CSY and the items' X_Y; Packet Tracer maps them to its cabinet widget's
// width and height). Design §4.
struct OwnSize {
    double width, height;
};

// IE-3400. Width: the user's placement in Packet Tracer, flush right of a first IE-3400 at 0/0
// (stop 5 re-check 2: X 0.154005; an earlier re-save 0.154418, 0.0004 or half a pixel apart).
// UNVERIFIED height: the width times the picture's 380/229 (art/PhysicalView/Devices/IE3400.png)
// times the cabinet's width/height, 0.514 (the inner area of art/RackView/ICP/gRealIcpCabinet_frame*.png)
// to 0.539 (an earlier screen measurement): 0.131 to 0.138; the larger, so rows never overlap.
constexpr OwnSize kIe3400Size{0.154, 0.138};
// UNVERIFIED: PLC-PT, not placed in Packet Tracer; the IE-3400's scale applied to its pictures,
// art/PhysicalView/Devices/iRealPLC.png (482 x 331) and PLC-PT-CircuitBreaker-ON.png (116 x 331)
// side by side: (482 + 116) / 229 x 0.154 wide, 331 / 380 x 0.138 tall.
constexpr OwnSize kPlcSize{0.402, 0.120};
// UNVERIFIED: any other model, the largest known width and height (so it overlaps nothing).
constexpr OwnSize kOwnFallbackSize{0.402, 0.138};
// Positions closer than this count as touching, not overlapping: Packet Tracer's own drag noise
// (Y 0.0006 for a device the user put at the top) and rounding (about a pixel of the cabinet).
constexpr double kOwnTolerance = 0.001;

OwnSize ownSize(const QString &model)
{
    if (model == u"IE-3400")
        return kIe3400Size;
    if (model == u"PLC-PT")
        return kPlcSize;
    return kOwnFallbackSize;
}

// The items of an own container that name a device's NODE (PO_UUID set).
std::vector<Element *> deviceItems(Element &container)
{
    Element *items = container.child(u"ICP_ITEMS");
    std::vector<Element *> out;
    if (items)
        for (Element *item : items->all(u"ICP_ITEM"))
            if (!item->textOf(u"PO_UUID").isEmpty())
                out.push_back(item);
    return out;
}

// The spot for a new device of `size` in an own container, packed as the user does in Packet Tracer
// (stop 5 re-check 2): side by side from the top left, each device's left edge at the previous one's
// right edge, a new row below the row's devices when the next one does not fit in the width. Every
// device item is a rectangle (its X_Y and its model's size); the spots tried are (0, 0), right of
// each device at its top and below each device at the left edge, top to bottom and left to right;
// the first inside the cabinet that overlaps no device wins. So a device that was removed leaves its
// spot free, and one Packet Tracer or the user placed is kept clear of. Empty when the cabinet is full.
std::optional<QPointF> freeOwnSpot(Element &container, const QHash<QString, Element *> &byNode, OwnSize size)
{
    std::vector<QRectF> taken;
    for (const Element *item : deviceItems(container)) {
        const QStringList xy = item->textOf(u"X_Y").split('_');
        const Element *device = byNode.value(item->textOf(u"PO_UUID"));
        const OwnSize itemSize = device ? ownSize(modelOf(*device)) : kOwnFallbackSize;
        taken.emplace_back(xy.value(0).toDouble(), xy.value(1).toDouble(), itemSize.width, itemSize.height);
    }
    std::vector<QPointF> spots = {{0, 0}};
    for (const QRectF &rect : taken) {
        spots.emplace_back(rect.right(), rect.top());
        spots.emplace_back(0, rect.bottom());
    }
    std::stable_sort(spots.begin(), spots.end(),
                     [](const QPointF &a, const QPointF &b) { return a.y() != b.y() ? a.y() < b.y() : a.x() < b.x(); });
    for (const QPointF &spot : spots) {
        if (spot.x() + size.width > 1 + kOwnTolerance || spot.y() + size.height > 1 + kOwnTolerance)
            continue;
        const QRectF wanted(spot, QSizeF(size.width, size.height));
        const auto overlaps = [&](const QRectF &rect) {
            return wanted.left() < rect.right() - kOwnTolerance && rect.left() < wanted.right() - kOwnTolerance
                && wanted.top() < rect.bottom() - kOwnTolerance && rect.top() < wanted.bottom() - kOwnTolerance;
        };
        if (std::none_of(taken.begin(), taken.end(), overlaps))
            return spot;
    }
    return std::nullopt;
}

// The first own container in `parent` of the template container's kind (TYPE and NAME, with items)
// with room for a device of `size`; `spot` gets its place. Null if there is none.
Element *sharedOwnContainer(Element &parent, const Element &templateContainer, const QHash<QString, Element *> &byNode,
                            OwnSize size, QPointF *spot)
{
    for (Element *node : nodesIn(parent)) {
        if (node->textOf(u"TYPE") != templateContainer.textOf(u"TYPE") || node->textOf(u"NAME") != templateContainer.textOf(u"NAME")
            || !node->child(u"ICP_ITEMS"))
            continue;
        if (const auto free = freeOwnSpot(*node, byNode, size)) {
            *spot = *free;
            return node;
        }
    }
    return nullptr;
}

// Puts the device with the NODE `node` at `spot` of the shared own container, in the three places
// Packet Tracer's own files keep equal: a copy of the template container's item for the device (X_Y),
// the device's ICP_CONTAINER_SCENE_X/Y and the NODE's ICP_CSX/ICP_CSY. Packet Tracer reads only the
// NODE's on opening and sets the other two from it.
void placeInSharedContainer(Element &container, const Element &templateContainer, const QString &templateNode,
                            QPointF spot, Element &device, Element &node)
{
    const QString x = QString::number(spot.x()), y = QString::number(spot.y());
    const QString newNode = node.textOf(u"UUID_STR");
    const Element *templateItems = templateContainer.child(u"ICP_ITEMS");
    const Element *templateItem = nullptr;
    if (templateItems)
        for (const Element *item : templateItems->all(u"ICP_ITEM"))
            if (item->textOf(u"PO_UUID") == templateNode)
                templateItem = item;
    if (Element *items = container.child(u"ICP_ITEMS"); items && templateItem) {
        auto item = templateItem->clone();
        item->setChildText("X_Y", x + "_" + y);
        for (const char *field : {"PO_UUID", "ID"})
            if (item->child(QString::fromLatin1(field)))
                item->setChildText(field, newNode);
        items->insert(int(items->children.size()), std::move(item));
    }
    Element *workspace = device.child(u"WORKSPACE");
    if (Element *cpur = workspace ? workspace->child(u"PHYSICAL_CPUR") : nullptr) {
        if (Element *sceneX = cpur->child(u"ICP_CONTAINER_SCENE_X"))
            sceneX->text = x;
        if (Element *sceneY = cpur->child(u"ICP_CONTAINER_SCENE_Y"))
            sceneY->text = y;
    }
    node.setChildText("ICP_CSX", x);
    node.setChildText("ICP_CSY", y);
}

} // namespace

PtTemplateCloner::PtTemplateCloner(PtTemplateLibrary &library, PtIds &ids) : m_library(library), m_ids(ids) {}

Element *PtTemplateCloner::addDevice(Element &root, const QString &ptType, const QString &model, const QString &name)
{
    Element *workspace = root.child(u"PHYSICALWORKSPACE");
    Element *network = root.child(u"NETWORK");
    Element *devices = network ? network->child(u"DEVICES") : nullptr;
    const auto tpl = workspace && devices ? m_library.deviceTemplate(ptType, model) : std::nullopt;
    if (!tpl)
        return nullptr;
    const QHash<QString, Element *> byNode = devicesByNode(*devices);

    // Everything that can fail is decided before the document changes.
    Element *rack = nullptr;
    int rackX = 0;
    std::optional<PtRackTemplate> newRack, newStrip;
    if (tpl->containerKind == PtContainerKind::Rack) {
        rack = lastUsedRack(*workspace, byNode);
        if (!rack)
            rack = ptHomeRack(*workspace);
        if (!rack)
            return nullptr;
        rackX = nextRackX(*rack, byNode, m_library);
        // A full last strip gets a new strip in the next free slot (below its devices) first, then the
        // device in the slot below that new strip.
        // Without a strip in the library the device goes on the full strip (Packet Tracer adds one).
        int needed = m_library.rackHeight(model);
        if (devicesOnLastStrip(*rack, byNode) >= kDevicesPerStrip) {
            newStrip = m_library.rackTemplate();
            if (newStrip)
                needed += m_library.rackHeight(modelOf(*newStrip->pddDevice));
        }
        // UNVERIFIED (design §4): the rack's capacity, the highest rack top seen in the library.
        if (rackX + needed > m_library.rackCapacity()) {
            newStrip.reset(); // the new rack has a strip of its own
            newRack = m_library.rackTemplate();
            if (!newRack)
                return nullptr;
        }
    }

    // The document's values are reserved once: every value added since came from m_ids.
    if (m_reserved != &root) {
        m_ids.reserve(root);
        m_reserved = &root;
    }
    auto device = tpl->device->clone();
    auto node = tpl->node->clone();
    ptRegenerateDevice(*device, *node, m_ids);

    switch (tpl->containerKind) {
    case PtContainerKind::Rack:
        if (newRack) {
            rack = &addRack(root, *devices, *rack, *newRack, m_ids);
            rackX = m_library.rackHeight(modelOf(*newRack->pddDevice));
        } else if (newStrip) {
            // At Y 0, as Network Devices.pkt's strip in place (only a new rack's first strip has Y 200).
            addStrip(root, *devices, *rack, *newStrip, m_ids, QString::number(rackX), "0");
            rackX += m_library.rackHeight(modelOf(*newStrip->pddDevice));
        }
        return &put(root, *devices, *rack, std::move(device), std::move(node), name, QString::number(rackX), QString());
    case PtContainerKind::Office: {
        Element *office = deskContainer(*workspace, byNode, tpl->container);
        if (!office)
            office = &nodeAtNamePath(*workspace, tpl->container, m_ids);
        const QPoint spot = firstFreeDeskSpot(*office);
        return &put(root, *devices, *office, std::move(device), std::move(node), name, QString::number(spot.x()), QString::number(spot.y()));
    }
    case PtContainerKind::Own: {
        // Several devices share one container, each at its own spot, as in Packet Tracer's
        // icp-demo-1.pka; a new container only when the panel has none with a free spot.
        Element &parent = nodeAtNamePath(*workspace, holderOf(*tpl->container), m_ids);
        const QString templateNode = tpl->node->textOf(u"UUID_STR"), newNode = node->textOf(u"UUID_STR");
        QPointF spot;
        if (Element *shared = sharedOwnContainer(parent, *tpl->container, byNode, ownSize(model), &spot)) {
            placeInSharedContainer(*shared, *tpl->container, templateNode, spot, *device, *node);
            return &put(root, *devices, *shared, std::move(device), std::move(node), name, QString(), QString());
        }
        Element &own = addOwnContainer(parent, *tpl->container, templateNode, newNode, m_ids);
        return &put(root, *devices, own, std::move(device), std::move(node), name, QString(), QString());
    }
    }
    return nullptr;
}

// ---- PtModuleSwapper ----

namespace {

// The name the catalog gives the model's first built-in port; "" if it names none.
QString firstBuiltInName(const QString &model)
{
    if (const DeviceModel *known = findModel(model); known && !known->ports.empty())
        return known->ports.front().name;
    if (const PtModelLayout *layout = findPtModel(model); layout && !layout->builtIn.empty())
        return layout->builtIn.front().name;
    return {};
}

// Whether a freshly fitted card's ports are on (design §6): as the model's first built-in port is in
// its library template. That port sits in the non-removable *-BUILTIN module on PT8200 and ISR4331.
bool freshCardPower(const Element &device, PtTemplateLibrary &library)
{
    const Element *engine = device.child(u"ENGINE");
    const QString ptType = engine ? engine->textOf(u"TYPE") : QString();
    const QString model = modelOf(device);
    const QString builtIn = firstBuiltInName(model);
    const auto tpl = builtIn.isEmpty() ? std::nullopt : library.deviceTemplate(ptType, model);
    if (Element *tplEngine = tpl ? tpl->device->child(u"ENGINE") : nullptr) {
        for (const PtPortRef &ref : ptPortNames(*tplEngine))
            if (ref.slotIndex < 0 && ref.name == builtIn)
                return ref.port->textOf(u"POWER") == u"true";
    }
    // UNVERIFIED (design §6): without a template port to follow, a router's cards are off (as on the
    // library's 1841, 1941, 2911 and ISR4331) and any other device's on (as on switches and hosts).
    return ptType != u"Router";
}

// The LINKs of NETWORK/LINKS naming one of `ports` of the device whose SAVE_REF_ID is `ref` go.
void removeLinks(Element &root, const QString &ref, const QStringList &ports)
{
    Element *network = root.child(u"NETWORK");
    Element *links = network ? network->child(u"LINKS") : nullptr;
    if (!links || ref.isEmpty() || ports.isEmpty())
        return;
    for (Element *link : links->all(u"LINK")) {
        const Element *cable = link->child(u"CABLE");
        if (!cable)
            continue;
        const std::vector<Element *> ends = cable->all(u"PORT"); // the FROM end's, then the TO end's
        const auto names = [&](const char *side, size_t end) {
            return cable->textOf(QString::fromLatin1(side)) == ref && end < ends.size() && ports.contains(ends[end]->text.trimmed());
        };
        if (names("FROM", 0) || names("TO", 1))
            links->remove(link);
    }
}

// A cloned card's own SLOTs (HWIC-1GE-SFP's SFP sub-slot) are empty, as Packet Tracer fits it.
void emptyNestedSlots(Element &module)
{
    std::vector<Element *> nested;
    collectNamed(module, u"SLOT", nested);
    for (auto it = nested.rbegin(); it != nested.rend(); ++it) // inner slots before the ones holding them
        for (Element *inner : (*it)->all(u"MODULE"))
            (*it)->remove(inner);
}

// Packet Tracer's fresh-card state (design §6, research §7.2): no address, POWER as the model's,
// serial ports clocking, UP_METHOD 5 as on the cards Packet Tracer fitted itself (the library
// files' 1941/2911/ISR4331 cards and the stop 4 re-save's).
void resetPorts(Element &module, bool power)
{
    for (Element *port : module.all(u"PORT")) {
        for (const char *field : {"IP", "SUBNET"})
            if (Element *e = port->child(QString::fromLatin1(field)))
                e->text.clear();
        if (Element *e = port->child(u"UP_METHOD"))
            e->text = QStringLiteral("5");
        if (Element *e = port->child(u"POWER"))
            e->text = power ? QStringLiteral("true") : QStringLiteral("false");
        if (Element *e = port->child(u"CLOCKRATEFLAG"); e && isSerialPort(*port))
            e->text = QStringLiteral("true");
    }
}

// The device-level entries naming a port (research §7.3): DHCP and DHCPv6 client ports, and on
// Server-PT its DHCP server and NDv6 ports.
std::vector<Element *> portNameEntries(Element &engine)
{
    std::vector<Element *> out = at(engine, "DHCP_CLIENT/PORT_DATA_MAP/PORT_DATA_ENTRY/PORT");
    for (Element *e : at(engine, "DHCPV6_MAIN/ENABLED_PORTS/PORT/PORT_NAME"))
        out.push_back(e);
    if (Element *servers = engine.child(u"DHCP_SERVERS")) {
        std::vector<Element *> ports;
        collectNamed(*servers, u"ASSOCIATED_PORT", ports);
        for (Element *port : ports)
            if (Element *name = port->child(u"NAME"))
                out.push_back(name);
    }
    if (Element *nd = engine.child(u"NDV6"))
        collectNamed(*nd, u"PORT_NAME", out);
    return out;
}

// UNVERIFIED (design §6): Packet Tracer keeps the portNameEntries per port (one per port of every
// Server-PT in the library), so an entry whose port went with its card goes too, with the element
// holding it (PORT_DATA_ENTRY, PORT, ASSOCIATED_PORT or PORT_DATA_PAIR).
void dropPortEntries(Element &engine, const QStringList &gone)
{
    for (Element *entry : portNameEntries(engine)) {
        Element *holder = entry->parent;
        if (gone.contains(entry->text.trimmed()) && holder && holder->parent)
            holder->parent->remove(holder);
    }
}

QStringList named(const QStringList &names)
{
    QStringList out;
    for (const QString &name : names)
        if (!name.isEmpty())
            out << name;
    return out;
}

} // namespace

PtModuleSwapper::PtModuleSwapper(PtTemplateLibrary *library, PtIds &ids) : m_library(library), m_ids(ids) {}

bool PtModuleSwapper::swap(Element &root, Element &device, int slotIndex, const QString &moduleId)
{
    Element *engine = device.child(u"ENGINE");
    const std::vector<const Element *> removable = engine ? ptRemovableSlots(*engine) : std::vector<const Element *>();
    if (slotIndex < 0 || size_t(slotIndex) >= removable.size())
        return false;
    // Everything that can fail is decided before the document changes.
    const Element *card = nullptr;
    if (!moduleId.isEmpty()) {
        card = m_library ? m_library->moduleTemplate(moduleId) : nullptr;
        if (!card)
            return false;
    }
    const bool power = card && freshCardPower(device, *m_library);
    Element &slot = *const_cast<Element *>(removable[size_t(slotIndex)]); // a SLOT of the caller's device

    // The old card goes with its ports' configuration and cables.
    QStringList oldPorts; // the slot's ports in order; "" where unnamed
    for (const PtPortRef &ref : ptPortNames(*engine))
        if (ref.slotIndex == slotIndex)
            oldPorts << ref.name;
    Element *config = engine->child(u"RUNNINGCONFIG");
    if (Element *old = slot.child(u"MODULE")) {
        removeLinks(root, engine->textOf(u"SAVE_REF_ID"), named(oldPorts));
        if (config)
            removeInterfaceBlocks(*config, named(oldPorts));
        slot.remove(old);
    }
    if (!card) {
        dropPortEntries(*engine, named(oldPorts));
        return true;
    }

    // The library's card, after the slot's TYPE, with new MACs.
    if (m_reserved != &root) {
        m_ids.reserve(root);
        m_reserved = &root;
    }
    EngineParts parts;
    collect(*engine, parts);
    const QString base = firstEthernetMac(parts.modulePorts);
    auto copy = card->clone();
    emptyNestedSlots(*copy);
    const Element *type = slot.child(u"TYPE");
    Element &module = slot.insert(type ? slot.indexOf(type) + 1 : 0, std::move(copy));
    std::vector<Element *> ports;
    for (Element *port : module.all(u"PORT"))
        if (!port->textOf(u"MACADDRESS").isEmpty())
            ports.push_back(port);
    std::vector<Element *> ethernet;
    std::copy_if(ports.begin(), ports.end(), std::back_inserter(ethernet), [](const Element *port) { return !isSerialPort(*port); });
    giveModuleMacs(ethernet, m_ids);
    giveSerialMacs(ports, base, m_ids);
    resetPorts(module, power);

    // A running-config block per new port on IOS devices (the only ones with configuration lines),
    // placed among the ports as Packet Tracer lists them: built-in ports, then each slot's.
    std::vector<PtPortRef> refs = ptPortNames(*engine);
    std::stable_sort(refs.begin(), refs.end(), [](const PtPortRef &a, const PtPortRef &b) { return a.slotIndex < b.slotIndex; });
    QStringList portOrder, newPorts;
    std::vector<ConfigBlock> blocks;
    for (const PtPortRef &ref : refs) {
        if (!ref.name.isEmpty())
            portOrder << ref.name;
        if (ref.slotIndex != slotIndex)
            continue;
        newPorts << ref.name;
        if (ref.name.isEmpty())
            continue;
        ConfigBlock block{"interface " + ref.name, {QStringLiteral(" no ip address")}};
        if (isSerialPort(*ref.port))
            block.lines << QStringLiteral(" clock rate 2000000");
        // UNVERIFIED (design §6) for cards that come up powered: the library's only PT8200 with
        // NIM-2T is powered off with an empty running config.
        if (!power)
            block.lines << QStringLiteral(" shutdown");
        blocks.push_back(block);
    }
    if (config && config->child(u"LINE"))
        insertInterfaceBlocks(*config, blocks, portOrder);

    // Device-level entries naming an old port name its successor on the new card.
    QHash<QString, QString> renamed;
    for (qsizetype i = 0; i < std::min(oldPorts.size(), newPorts.size()); ++i)
        if (!oldPorts[i].isEmpty() && !newPorts[i].isEmpty())
            renamed.insert(oldPorts[i], newPorts[i]);
    for (Element *entry : portNameEntries(*engine))
        if (const auto it = renamed.constFind(entry->text.trimmed()); it != renamed.constEnd())
            entry->text = *it;
    QStringList gone = named(oldPorts);
    for (const QString &port : newPorts)
        gone.removeAll(port);
    dropPortEntries(*engine, gone);
    return true;
}

} // namespace sim
