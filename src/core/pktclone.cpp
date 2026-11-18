#include "core/pktclone.h"

#include <QHash>
#include <QRegularExpression>
#include <QUuid>

#include <iterator>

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

// MAC rules (design §3, research §2). Each MODULE with two or more MAC-bearing non-serial ports is one
// block (a new 5-byte base, then 01, 02, … in port document order); one such port gets a full MAC.
// Serial ports take the first MAC of the built-in module (else of the first non-serial port).
// Returns that first MAC, the base of the device's port addresses.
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
    QString base;
    for (Element *module : modules) {
        const std::vector<Element *> &ports = portsOf[module];
        const QString block = ports.size() >= 2 ? ids.macBlock() : QString();
        for (size_t i = 0; i < ports.size(); ++i)
            setPortMac(*ports[i], block.isEmpty() ? ids.mac() : block + hex2(uint(i + 1)));
        if (base.isEmpty() && module->textOf(u"TYPE").startsWith(u"eNonRemovable"))
            base = ports.front()->textOf(u"MACADDRESS");
    }
    if (base.isEmpty() && !modules.empty())
        base = portsOf[modules.front()].front()->textOf(u"MACADDRESS");
    QString serialMac = base;
    for (Element *port : parts.modulePorts) {
        if (!isSerialPort(*port))
            continue;
        if (serialMac.isEmpty())
            serialMac = ids.mac();
        setPortMac(*port, serialMac);
    }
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

} // namespace sim
