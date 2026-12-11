#include "core/pktexport.h"

#include "core/pktcheck.h"
#include "core/pktclone.h"
#include "core/pktimport.h"
#include "core/pktlibrary.h"
#include "core/pktports.h"
#include "core/placeholder.h"
#include "core/topology.h"

#include <QDir>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace sim {

namespace {

using ptxml::Element;

QString boolText(bool value) { return value ? QStringLiteral("true") : QStringLiteral("false"); }

// Packet Tracer keeps positions in whole and half units ("413.5", "516").
QString positionText(double netsim)
{
    const double value = std::round(netsim / kPositionScale * 2) / 2;
    return QString::number(value == 0 ? 0.0 : value, 'g', 15);
}

// The logical workspace size X_PN and Y_PN are shares of (research §3.3).
constexpr double kLogicalShare = 4000;

// The NODE with that UUID_STR anywhere below `root`.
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

// The physical NODE a DEVICE's WORKSPACE/PHYSICAL ends in, or null.
Element *physicalNodeOf(Element &root, const Element &device)
{
    const Element *workspace = device.child(u"WORKSPACE");
    const QString path = workspace ? workspace->textOf(u"PHYSICAL") : QString();
    Element *physical = root.child(u"PHYSICALWORKSPACE");
    return path.isEmpty() || !physical ? nullptr : nodeWithUuid(*physical, path.section(',', -1).trimmed());
}

// EXT_PORT_MGR names devices by their names (old -> new). In one pass, so that two devices that
// swapped names swap here too.
void renameExternalPorts(Element &root, const QHash<QString, QString> &renamed)
{
    Element *ports = root.child(u"EXT_PORT_MGR");
    if (!ports || renamed.isEmpty())
        return;
    for (Element *context : ports->all(u"CONTEXT")) {
        Element *name = context->child(u"DEV_NAME");
        if (name && renamed.contains(name->text.trimmed()))
            name->text = renamed.value(name->text.trimmed());
    }
}

// Writes the values of one device that differ from its snapshot into its DEVICE element.
struct DeviceWriter {
    Element &root;
    Element &device;
    const Device &dev;
    const OwnedState &before;
    const OwnedState &after;
    QStringList &warnings;
    QHash<QString, QString> &renamed; // old ENGINE/NAME -> new, for EXT_PORT_MGR
    // What the file holds afterwards: `after`, except items that could not be written keep their
    // old value, so the next save tries (and reports) them again.
    OwnedState stored = after;

    // An element NetSim owns is written where the file has it; a file without it gets nothing
    // made up, and the user is told. Returns whether it was written.
    bool set(Element *parent, QStringView child, const QString &value, const QString &what)
    {
        Element *leaf = parent ? parent->child(child) : nullptr;
        if (leaf)
            leaf->text = value;
        else
            warn(QString("%1: the file has no place for %2; that change is not saved").arg(dev.name, what));
        return leaf != nullptr;
    }
    void warn(const QString &message)
    {
        if (!warnings.contains(message))
            warnings << message;
    }

    void write()
    {
        Element *engine = device.child(u"ENGINE");
        if (!engine)
            return;
        writeName(*engine);
        if (after.hostname != before.hostname && !after.hostname.isEmpty()
            && !set(engine, u"SYS_NAME", after.hostname, "the hostname"))
            stored.hostname = before.hostname;
        writePosition();
        writePorts(*engine);
        writeVlans(*engine);
        writeConfig(*engine);
        writeWireless(*engine);
    }

    // The network name and the key (see Importer::importWireless for where they live). A file
    // whose security NetSim cannot represent keeps its security fields: only the name is
    // written. A computer also keeps its CURRENT_PROFILE in step with WIRELESS_COMMON.
    void writeWireless(Element &engine)
    {
        if (after.ssid == before.ssid && after.wirelessKey == before.wirelessKey)
            return;
        const bool accessPoint = dev.kind() == DeviceKind::AccessPoint;
        Element *wireless = engine.child(accessPoint ? u"WIRELESS_SERVER" : u"WIRELESS_CLIENT");
        Element *common = wireless ? wireless->child(u"WIRELESS_COMMON") : nullptr;
        Element *profile = nullptr;
        if (Element *current = wireless && !accessPoint ? wireless->child(u"CURRENT_PROFILE") : nullptr)
            profile = current->child(u"WIRELESS_PROFILE");
        if (!common) {
            warn(QString("%1: the file has no wireless settings; wireless changes are not saved").arg(dev.name));
            stored.ssid = before.ssid;
            stored.wirelessKey = before.wirelessKey;
            stored.wirelessAuth = before.wirelessAuth;
            return;
        }
        if (after.ssid != before.ssid) {
            const bool written = set(common, u"SSID", after.ssid, "the network name");
            if (written && profile)
                set(profile, u"SSID", after.ssid, "the network name");
            if (!written)
                stored.ssid = before.ssid;
        }
        if (after.wirelessKey == before.wirelessKey)
            return;
        const QString auth = common->textOf(u"AUTHEN_TYPE"), encrypt = common->textOf(u"ENCRYPT_TYPE");
        if (!(auth == "0" || (auth == "4" && encrypt == "4"))) {
            warn(QString("%1: its wireless security is one NetSim cannot represent; the key change is not saved").arg(dev.name));
            stored.wirelessKey = before.wirelessKey;
            stored.wirelessAuth = before.wirelessAuth;
            return;
        }
        const bool secured = !after.wirelessKey.isEmpty();
        const QString authValue = secured ? "4" : "0";
        Element *keys = common->child(u"WEP_PROCESS");
        if (!keys && secured) {
            auto made = std::make_unique<Element>();
            made->name = "WEP_PROCESS";
            made->append("KEY");
            made->append("USERID");
            made->append("PASSWORD");
            made->append("ENCRYPTION");
            const int channel = common->indexOf(common->child(u"STANDARD_CHANNEL"));
            keys = &common->insert(channel >= 0 ? channel + 1 : int(common->children.size()), std::move(made));
        }
        const bool written = set(common, u"AUTHEN_TYPE", authValue, "the key") && set(common, u"ENCRYPT_TYPE", authValue, "the key");
        if (keys) {
            keys->setChildText("KEY", after.wirelessKey);
            keys->setChildText("ENCRYPTION", authValue);
        }
        if (profile) {
            set(profile, u"AUTHEN_TYPE", authValue, "the key");
            set(profile, u"ENCRYPT_TYPE", authValue, "the key");
            set(profile, u"WEP_KEY", after.wirelessKey, "the key");
        }
        if (!written) {
            stored.wirelessKey = before.wirelessKey;
            stored.wirelessAuth = before.wirelessAuth;
        }
    }

    // Only the owned lines that changed; STARTUPCONFIG is the user's to save in Packet Tracer.
    void writeConfig(Element &engine)
    {
        if (after.config == before.config)
            return;
        Element *config = engine.child(u"RUNNINGCONFIG");
        if (!config) {
            warn(QString("%1: the file has no running configuration; configuration changes are not saved").arg(dev.name));
            stored.config = before.config;
            return;
        }
        QStringList unmatched;
        mergeRunningConfig(*config, before.config, after.config, &unmatched);
        // A line that is not there cannot be removed; trying again next time would not find it
        // either (and would add the new lines twice), so the stored state is `after` regardless.
        for (const QString &line : unmatched) {
            warn(QString("%1: \"%2\" is not in the file's running configuration as NetSim wrote it; if Packet Tracer "
                         "spells it differently, it is still there")
                     .arg(dev.name, line));
        }
    }

    void writeName(Element &engine)
    {
        if (after.name == before.name)
            return;
        const QString old = engine.textOf(u"NAME");
        if (!set(&engine, u"NAME", after.name, "the name")) {
            stored.name = before.name;
            return;
        }
        // The device's place in the physical workspace carries its name too.
        if (Element *node = physicalNodeOf(root, device))
            set(node, u"NAME", after.name, "the name");
        // EXT_PORT_MGR names devices too; renamed once all devices are known (names may swap).
        if (!old.isEmpty())
            renamed.insert(old, after.name);
    }

    void writePosition()
    {
        if (after.x == before.x && after.y == before.y)
            return;
        Element *workspace = device.child(u"WORKSPACE");
        Element *logical = workspace ? workspace->child(u"LOGICAL") : nullptr;
        if (!logical)
            return;
        // Inside a cluster positions are relative to it; NetSim shows clusters flattened, so
        // such a device keeps its position.
        const Element *clusters = root.child(u"CLUSTERS");
        const Element *rootCluster = clusters ? clusters->child(u"ROOTCLUSTER") : nullptr;
        const QString cluster = logical->textOf(u"DEVCLUSTERID");
        if (!cluster.isEmpty() && (!rootCluster || cluster != rootCluster->textOf(u"CLUSTERID"))) {
            warn(QString("%1 is inside a Packet Tracer cluster; its new position is not saved").arg(dev.name));
            stored.x = before.x; // reported again on the next save
            stored.y = before.y;
            return;
        }
        const auto move = [&](QStringView axis, QStringView share, double now, double &kept, double was) {
            if (now == was)
                return;
            const Element *leaf = logical->child(axis);
            const double from = leaf ? leaf->text.toDouble() : 0;
            if (!set(logical, axis, positionText(now), "the position"))
                kept = was;
            else
                followLogicalPosition(*workspace, share, positionText(now).toDouble() - from);
        };
        move(u"X", u"X_PN", after.x, stored.x, before.x);
        move(u"Y", u"Y_PN", after.y, stored.y, before.y);
    }

    // X_PN and Y_PN of a device in a rack, on a table or in a cabinet follow its logical position:
    // Packet Tracer keeps them at (logical position + an offset of its own) / 4000 and moves them with
    // it (research §3.3; its round 2 re-save moved five switches and a power distribution device by
    // one unit and their X_PN by 1/4000). Directly in an office (a place, NODE TYPE 0 to 3) they are
    // the physical position's and stay; so does a value Packet Tracer left at 0 (seen in cabinets).
    void followLogicalPosition(Element &workspace, QStringView share, double delta)
    {
        Element *cpur = workspace.child(u"PHYSICAL_CPUR");
        Element *value = cpur ? cpur->child(share) : nullptr;
        Element *physical = root.child(u"PHYSICALWORKSPACE");
        if (!value || !physical || delta == 0 || value->text.toDouble() == 0)
            return;
        const Element *container = nodeWithUuid(*physical, cpur->textOf(u"CONTAINER_ID"));
        bool numeric = false;
        const int type = container ? container->textOf(u"TYPE").toInt(&numeric) : -1;
        if (!numeric || type <= 3)
            return;
        value->text = QString::number((value->text.toDouble() * kLogicalShare + delta) / kLogicalShare, 'g', 12);
    }

    void writePorts(Element &engine)
    {
        if (after.ports.empty())
            return;
        QHash<QString, const OwnedPort *> previous;
        for (const OwnedPort &port : before.ports)
            previous.insert(port.name, &port);
        QHash<QString, Element *> elements;
        for (const PtPortRef &ref : ptPortNames(engine)) {
            if (!ref.name.isEmpty() && !elements.contains(ref.name))
                elements.insert(ref.name, ref.port);
        }
        const bool computer = dev.kind() == DeviceKind::Pc;
        for (size_t i = 0; i < after.ports.size(); ++i) {
            const OwnedPort &now = after.ports[i];
            OwnedPort &kept = stored.ports[i];
            const OwnedPort *was = previous.value(now.name);
            if (!was)
                continue; // a port of a module left out of the file
            Element *port = elements.value(now.name);
            const QString what = now.name + "'s settings";
            const auto field = [&](QStringView name, const QString &value) { return set(port, name, value, what); };
            const bool dhcpWritten = now.dhcp == was->dhcp || field(u"PORT_DHCP_ENABLE", boolText(now.dhcp));
            if (!dhcpWritten)
                kept.dhcp = was->dhcp;
            // Packet Tracer's own forms (a 9.0.1 re-save): a DHCP computer has empty address
            // fields and UP_METHOD 1, a static one UP_METHOD 5. A field the file lacks is empty
            // already; UP_METHOD is written where the file has it.
            const auto clear = [&](QStringView name) {
                if (Element *leaf = port ? port->child(name) : nullptr)
                    leaf->text.clear();
            };
            const auto upMethod = [&](const QString &value) {
                if (Element *leaf = port ? port->child(u"UP_METHOD") : nullptr)
                    leaf->text = value;
            };
            if (computer && now.dhcp && !was->dhcp && dhcpWritten) {
                clear(u"IP");
                clear(u"SUBNET");
                clear(u"PORT_GATEWAY");
                upMethod(QStringLiteral("1"));
            }
            if (computer && !now.dhcp && was->dhcp && dhcpWritten)
                upMethod(QStringLiteral("5"));
            // A DHCP computer keeps whatever address fields the file had otherwise (its lease is
            // the simulation's). One that stops using DHCP gets all of them written: the file's
            // are the old lease's, not configuration.
            if (!now.dhcp) {
                const bool leftDhcp = was->dhcp;
                bool addressWritten = true;
                if ((leftDhcp || now.ip != was->ip) && !field(u"IP", now.ip)) {
                    kept.ip = was->ip;
                    addressWritten = false;
                }
                if ((leftDhcp || now.subnet != was->subnet) && !field(u"SUBNET", now.subnet)) {
                    kept.subnet = was->subnet;
                    addressWritten = false;
                }
                if (leftDhcp || now.gateway != was->gateway) {
                    bool written = field(u"PORT_GATEWAY", now.gateway);
                    if (computer)
                        written = set(&engine, u"GATEWAY", now.gateway, "the gateway") && written;
                    if (!written) {
                        kept.gateway = was->gateway;
                        addressWritten = false;
                    }
                }
                if (leftDhcp && !addressWritten)
                    kept.dhcp = was->dhcp; // still leaving DHCP next time: everything is written again
            }
            if (now.power != was->power && !field(u"POWER", boolText(now.power)))
                kept.power = was->power;
            if (now.description != was->description && !field(u"DESCRIPTION", now.description))
                kept.description = was->description;
            if (now.clockRateSet != was->clockRateSet && !field(u"CLOCKRATEFLAG", boolText(now.clockRateSet)))
                kept.clockRateSet = was->clockRateSet;
            if (now.clockRateSet && (!was->clockRateSet || now.clockRate != was->clockRate)
                && !field(u"CLOCKRATE", QString::number(now.clockRate))) {
                kept.clockRateSet = was->clockRateSet;
                kept.clockRate = was->clockRate;
            }
        }
    }

    void writeVlans(Element &engine)
    {
        if (after.vlans == before.vlans)
            return;
        Element *database = engine.child(u"VLANS");
        if (!database) {
            warn(QString("%1: the file has no VLAN database; VLAN changes are not saved").arg(dev.name));
            stored.vlans = before.vlans;
            return;
        }
        const auto find = [&](int number) -> Element * {
            for (Element *vlan : database->all(u"VLAN")) {
                if (vlan->attribute(u"number").toInt() == number)
                    return vlan;
            }
            return nullptr;
        };
        for (auto it = before.vlans.begin(); it != before.vlans.end(); ++it) {
            if (!after.vlans.contains(it.key())) {
                if (Element *gone = find(it.key()))
                    database->remove(gone);
            }
        }
        for (auto it = after.vlans.begin(); it != after.vlans.end(); ++it) {
            if (before.vlans.contains(it.key()) && before.vlans.value(it.key()) == it.value())
                continue;
            if (Element *existing = find(it.key())) {
                existing->setAttribute("name", it.value());
                continue;
            }
            auto vlan = std::make_unique<Element>();
            vlan->name = "VLAN";
            vlan->setAttribute("number", QString::number(it.key()));
            vlan->setAttribute("rspan", "0");
            vlan->setAttribute("name", it.value());
            // In number order, as Packet Tracer lists them.
            int index = int(database->children.size());
            for (int i = 0; i < int(database->children.size()); ++i) {
                const Element &other = *database->children[size_t(i)];
                if (other.name == u"VLAN" && other.attribute(u"number").toInt() > it.key()) {
                    index = i;
                    break;
                }
            }
            database->insert(index, std::move(vlan));
        }
    }
};

} // namespace

QString configKey(const QString &line)
{
    QString key = line.simplified().toLower(); // lower case: "dot1Q" and "dot1q" are one spelling
    static const QString allowed = QStringLiteral("switchport trunk allowed vlan ");
    if (key.startsWith(allowed)) {
        // "10,11,12" and "10-12" are the same list.
        QSet<int> vlans;
        bool ok = true;
        for (const QString &part : key.mid(allowed.size()).split(',', Qt::SkipEmptyParts)) {
            const QStringList range = part.split('-');
            bool lowOk = false, highOk = false;
            const int low = range.value(0).toInt(&lowOk);
            const int high = range.size() == 2 ? range[1].toInt(&highOk) : low;
            if (!lowOk || (range.size() == 2 && !highOk) || range.size() > 2 || high < low || high - low > 4094) {
                ok = false;
                break;
            }
            for (int vlan = low; vlan <= high; ++vlan)
                vlans.insert(vlan);
        }
        if (ok && !vlans.isEmpty())
            key = allowed + vlanList(vlans);
    }
    static const QString excluded = QStringLiteral("ip dhcp excluded-address ");
    if (key.startsWith(excluded)) {
        // A range of one address is that address.
        const QStringList parts = key.mid(excluded.size()).split(' ');
        if (parts.size() == 2 && parts[0] == parts[1])
            key = excluded + parts[0];
    }
    return key;
}

namespace {

// The kind of an owned line: lines of one kind replace each other where the old one was (a new
// address where the old one was, a new hostname at the top). Unknown lines are their own kind.
QString lineKind(const QString &key)
{
    if (key == u"no ip address")
        return QStringLiteral("ip address");
    if (key == u"no shutdown")
        return QStringLiteral("shutdown");
    if (key == u"no ip routing")
        return QStringLiteral("ip routing");
    static const QStringList kinds = {"hostname", "ip routing", "ip dhcp excluded-address", "ip route", "ip default-gateway",
                                      "network", "default-router", "dns-server", "description", "encapsulation dot1q",
                                      "switchport access vlan", "switchport trunk native vlan", "switchport trunk allowed vlan",
                                      "switchport trunk encapsulation", "switchport mode", "no switchport", "ip address",
                                      "ip helper-address", "clock rate", "shutdown"};
    for (const QString &kind : kinds) {
        if (key == kind || key.startsWith(kind + ' '))
            return kind;
    }
    return key;
}

// Global lines are placed next to the last global line of their group: "ip route" next to
// "ip route", "ip dhcp" next to "ip dhcp", "hostname" next to "hostname".
QString lineGroup(const QString &key)
{
    const QStringList words = key.split(' ');
    QString group = words.value(0);
    if ((group == u"ip" || group == u"no" || group == u"ipv6") && words.size() > 1)
        group += ' ' + words[1];
    if (group == u"ip default-gateway")
        group = QStringLiteral("ip route"); // a layer 2 switch's route, where routes are
    return group;
}

bool isBlockHeader(const QString &key) { return key.startsWith(u"interface ") || key.startsWith(u"ip dhcp pool "); }

// Interfaces that exist only by configuration: their block goes when NetSim deletes them.
bool isVirtualInterface(const QString &header)
{
    if (!header.startsWith(u"interface "))
        return false;
    const QString name = header.mid(10).trimmed();
    for (const char *prefix : {"vlan", "loopback", "tunnel", "port-channel"}) {
        if (name.startsWith(QLatin1String(prefix), Qt::CaseInsensitive))
            return true;
    }
    return name.contains('.');
}

// A number at the end of an interface name ("Vlan10" -> 10, "Fa0/0.20" after the dot -> 20).
int trailingNumber(const QString &text)
{
    int start = int(text.size());
    while (start > 0 && text[start - 1].isDigit())
        --start;
    return text.mid(start).toInt();
}

// Edits a RUNNINGCONFIG element: one LINE per configuration line, blocks are a line followed by
// its indented lines.
struct ConfigEditor {
    Element &config;
    QStringList *unmatched;

    int count() const { return int(config.children.size()); }
    QString text(int i) const
    {
        const Element &line = *config.children[size_t(i)];
        return line.name == u"LINE" ? line.text : QString();
    }
    QString key(int i) const { return configKey(text(i)); }
    bool indented(int i) const
    {
        const QString t = text(i);
        return t.startsWith(' ') || t.startsWith('\t');
    }
    // One past the indented lines of the block whose header is at `i`.
    int blockEnd(int i) const
    {
        int end = i + 1;
        while (end < count() && indented(end))
            ++end;
        return end;
    }
    // Where a block placed after the block at `i` starts: past its indented lines and its "!".
    int afterBlock(int i) const
    {
        const int end = blockEnd(i);
        return end < count() && text(end).trimmed() == u"!" ? end + 1 : end;
    }
    int indexOf(const Element *line) const { return config.indexOf(line); }
    Element *at(int i) const { return config.children[size_t(i)].get(); }
    int findBlock(const QString &header) const
    {
        const QString wanted = configKey(header);
        for (int i = 0; i < count(); ++i) {
            if (!indented(i) && key(i) == wanted)
                return i;
        }
        return -1;
    }
    // A global line: unindented, not a block of NetSim's ("interface", "ip dhcp pool").
    bool isGlobal(int i) const { return !indented(i) && !isBlockHeader(key(i)); }
    // Before the line configuration at the end ("line con 0", "end").
    int endOfGlobals() const
    {
        for (int i = 0; i < count(); ++i) {
            if (!indented(i) && (key(i).startsWith(u"line ") || key(i) == u"end"))
                return i;
        }
        return count();
    }
    Element *insertLine(int index, const QString &line)
    {
        auto element = std::make_unique<Element>();
        element->name = QStringLiteral("LINE");
        element->text = line;
        return &config.insert(index, std::move(element));
    }

    // Lines in `was` but not `now` go; lines in `now` but not `was` take the place of a removed
    // line of the same kind, or are placed after the line before them (block) or next to their
    // group (globals). `header` "" is the global lines.
    void mergeLines(const QString &header, const QStringList &was, const QStringList &now)
    {
        const bool global = header.isEmpty();
        // The lines of this block (or the global lines), by key.
        const auto lines = [&]() {
            std::vector<Element *> found;
            if (global) {
                for (int i = 0; i < count(); ++i) {
                    if (isGlobal(i))
                        found.push_back(at(i));
                }
            } else if (const int start = findBlock(header); start >= 0) {
                for (int i = start + 1; i < blockEnd(start); ++i)
                    found.push_back(at(i));
            }
            return found;
        };
        const auto find = [&](const QString &line, const QSet<Element *> &skip) -> Element * {
            const QString wanted = configKey(line);
            for (Element *element : lines()) {
                if (!skip.contains(element) && configKey(element->text) == wanted)
                    return element;
            }
            return nullptr;
        };

        // The old lines, found in the file.
        std::vector<std::pair<QString, Element *>> removed; // kind, line
        QSet<Element *> claimed;
        QSet<QString> unmatchedKinds; // kinds whose old line the file spells another way
        for (const QString &line : was) {
            if (now.contains(line))
                continue;
            if (Element *element = find(line, claimed)) {
                claimed.insert(element);
                removed.emplace_back(lineKind(configKey(line)), element);
                continue;
            }
            unmatchedKinds.insert(lineKind(configKey(line)));
            if (unmatched && configKey(line) != u"no ip address") // its absence says the same
                *unmatched << (global ? line.trimmed() : header + ": " + line.trimmed());
        }
        // The last line of a kind in this block (or among the globals).
        const auto lastOfKind = [&](const QString &kind) -> Element * {
            Element *last = nullptr;
            for (Element *element : lines()) {
                if (lineKind(configKey(element->text)) == kind)
                    last = element;
            }
            return last;
        };

        QHash<QString, Element *> placed; // new line -> its element
        for (int i = 0; i < int(now.size()); ++i) {
            const QString &line = now[i];
            if (was.contains(line))
                continue;
            const QString kind = lineKind(configKey(line));
            auto same = std::find_if(removed.begin(), removed.end(), [&](const auto &old) { return old.first == kind; });
            if (same != removed.end()) {
                same->second->text = line; // where the old one was
                placed.insert(line, same->second);
                removed.erase(same);
                continue;
            }
            // The old line of this kind is still there (spelled another way): the new one goes
            // after it, so that it is the one IOS applies last.
            if (unmatchedKinds.contains(kind)) {
                if (Element *last = lastOfKind(kind)) {
                    placed.insert(line, insertLine(indexOf(last) + 1, line));
                    continue;
                }
            }
            int index = -1;
            if (global) {
                const QString key = configKey(line);
                // The first DHCP line of the file: a "!" after it, as Packet Tracer writes it.
                if (lineGroup(key) == u"ip dhcp" && !hasDhcpLines()) {
                    index = globalPosition(key);
                    Element *first = insertLine(index, line);
                    if (index + 1 >= count() || text(index + 1).trimmed() != u"!")
                        insertLine(index + 1, QStringLiteral("!"));
                    placed.insert(line, first);
                    continue;
                }
                index = globalPosition(key);
            } else {
                const int start = findBlock(header);
                if (start < 0)
                    return; // the caller adds blocks the file does not have
                index = start + 1;
                // A new " shutdown" goes last in its block, as Packet Tracer writes it (after
                // " duplex auto" / " speed auto"); anything else after the nearest line before
                // it that the file has.
                if (kind == u"shutdown")
                    index = blockEnd(start);
                for (int j = i - 1; j >= 0 && kind != u"shutdown"; --j) {
                    Element *previous = placed.value(now[j], nullptr);
                    if (!previous)
                        previous = find(now[j], claimed);
                    if (previous) {
                        index = indexOf(previous) + 1;
                        break;
                    }
                }
            }
            placed.insert(line, insertLine(index, line));
        }
        for (const auto &old : removed)
            config.remove(old.second);
    }

    // Where a new global line goes.
    int globalPosition(const QString &key) const
    {
        const QString group = lineGroup(key);
        int last = -1;
        for (int i = 0; i < count(); ++i) {
            if (isGlobal(i) && lineGroup(this->key(i)) == group)
                last = i;
        }
        if (last >= 0)
            return last + 1;
        // Where Packet Tracer would print the first one.
        const auto after = [&](const QStringList &keys) {
            int found = -1;
            for (int i = 0; i < count(); ++i) {
                if (isGlobal(i) && keys.contains(this->key(i)))
                    found = i;
            }
            return found < 0 ? -1 : found + 1;
        };
        if (key == u"ip routing") {
            // Near the top: after "ip cef" (Packet Tracer prints it before "no ipv6 cef"), else
            // after "hostname".
            for (const QStringList &anchors : {QStringList{"ip cef", "no ip cef"}, QStringList{"no ipv6 cef"}}) {
                if (const int index = after(anchors); index >= 0)
                    return index;
            }
            for (int i = 0; i < count(); ++i) {
                if (isGlobal(i) && lineGroup(this->key(i)) == u"hostname")
                    return i + 1;
            }
        } else if (group == u"ip route") {
            for (int i = 0; i < count(); ++i) {
                if (isGlobal(i) && this->key(i) == u"ip classless")
                    return i + 1;
            }
        } else if (group == u"ip dhcp") {
            if (const int index = firstDhcpPosition(); index >= 0)
                return index;
        }
        return endOfGlobals();
    }

    // Where a router's first DHCP lines go, as Packet Tracer lays them out: after the hostname
    // and the (up to) four "!" that follow it. -1 without a hostname.
    int firstDhcpPosition() const
    {
        for (int i = 0; i < count(); ++i) {
            if (isGlobal(i) && lineGroup(key(i)) == u"hostname") {
                int index = i + 1;
                for (int separators = 0; separators < 4 && index < count() && text(index).trimmed() == u"!"; ++separators)
                    ++index;
                return index;
            }
        }
        return -1;
    }
    bool hasDhcpLines() const
    {
        for (int i = 0; i < count(); ++i) {
            if (!indented(i) && key(i).startsWith(u"ip dhcp "))
                return true;
        }
        return false;
    }

    // Where a block the file does not have goes: interfaces in Packet Tracer's port order, pools
    // after the pools, anything else before the line configuration.
    int blockPosition(const QString &header, const std::vector<ConfigBlock> &after) const
    {
        const QString wanted = configKey(header);
        // The file's interface blocks, in its order.
        std::vector<int> interfaces;
        for (int i = 0; i < count(); ++i) {
            if (!indented(i) && key(i).startsWith(u"interface "))
                interfaces.push_back(i);
        }
        const auto nameAt = [&](int i) { return key(i).mid(10); };
        if (wanted.startsWith(u"interface ")) {
            const QString name = wanted.mid(10);
            if (name.contains('.')) {
                // Right after its port and the subinterfaces numbered below it.
                const QString port = name.section('.', 0, 0);
                const int number = name.section('.', 1).toInt();
                int anchor = -1;
                for (int i : interfaces) {
                    const QString other = nameAt(i);
                    if (other == port || (other.section('.', 0, 0) == port && other.contains('.')
                                          && other.section('.', 1).toInt() < number))
                        anchor = i;
                }
                if (anchor >= 0)
                    return afterBlock(anchor);
            } else if (name.startsWith(u"vlan")) {
                // VLAN interfaces come last, by number.
                const int number = trailingNumber(name);
                for (int i : interfaces) {
                    if (nameAt(i).startsWith(u"vlan") && trailingNumber(nameAt(i)) > number)
                        return i;
                }
                if (!interfaces.empty())
                    return afterBlock(interfaces.back());
            } else {
                // After the interface NetSim lists before it, and that one's subinterfaces.
                int previous = -1;
                for (const ConfigBlock &block : after) {
                    if (configKey(block.header) == wanted)
                        break;
                    if (!configKey(block.header).startsWith(u"interface "))
                        continue;
                    if (const int i = findBlock(block.header); i >= 0 && !nameAt(i).contains('.'))
                        previous = i;
                }
                if (previous >= 0) {
                    int anchor = previous;
                    for (int i : interfaces) {
                        if (i > anchor && nameAt(i).section('.', 0, 0) == nameAt(previous) && nameAt(i).contains('.'))
                            anchor = i;
                    }
                    return afterBlock(anchor);
                }
                if (!interfaces.empty())
                    return interfaces.front();
            }
            if (!interfaces.empty())
                return afterBlock(interfaces.back());
        } else if (wanted.startsWith(u"ip dhcp pool ")) {
            int anchor = -1;
            for (int i = 0; i < count(); ++i) {
                if (!indented(i) && (key(i).startsWith(u"ip dhcp pool ") || key(i).startsWith(u"ip dhcp excluded-address ")))
                    anchor = i;
            }
            if (anchor >= 0)
                return afterBlock(anchor);
            if (const int index = firstDhcpPosition(); index >= 0)
                return index; // the router's first DHCP lines
        }
        return endOfGlobals();
    }

    void addBlock(const QString &header, const QStringList &lines, const std::vector<ConfigBlock> &after)
    {
        int index = blockPosition(header, after);
        insertLine(index++, header);
        for (const QString &line : lines)
            insertLine(index++, line);
        insertLine(index, QStringLiteral("!"));
    }

    void removeBlock(const QString &header, const QStringList &was)
    {
        const int start = findBlock(header);
        if (start < 0)
            return; // already gone
        if (isVirtualInterface(header)) {
            // The interface is gone, and with it everything configured on it.
            const int end = afterBlock(start);
            for (int i = end - 1; i >= start; --i)
                config.remove(at(i));
            return;
        }
        mergeLines(header, was, {});
        // A pool left with nothing goes; one with lines NetSim does not know keeps them (NetSim
        // shows them too). A physical port's block stays.
        const int rest = findBlock(header);
        if (rest >= 0 && !header.startsWith(u"interface ") && blockEnd(rest) == rest + 1) {
            const int end = afterBlock(rest);
            for (int i = end - 1; i >= rest; --i)
                config.remove(at(i));
        }
    }
};

} // namespace

void mergeRunningConfig(Element &runningConfig, const std::vector<ConfigBlock> &before, const std::vector<ConfigBlock> &after,
                        QStringList *unmatched)
{
    if (before == after)
        return;
    // Packet Tracer keeps VLANs in ENGINE/VLANS, not in its running configuration.
    const auto merged = [](const ConfigBlock &block) { return !block.header.startsWith(u"vlan "); };
    QHash<QString, const ConfigBlock *> was;
    for (const ConfigBlock &block : before) {
        if (merged(block))
            was.insert(block.header, &block);
    }
    QSet<QString> now;
    ConfigEditor editor{runningConfig, unmatched};
    for (const ConfigBlock &block : after) {
        if (!merged(block))
            continue;
        now.insert(block.header);
        const ConfigBlock *old = was.value(block.header, nullptr);
        const bool inFile = block.header.isEmpty() || editor.findBlock(block.header) >= 0;
        if (old && *old == block)
            continue;
        if (inFile)
            editor.mergeLines(block.header, old ? old->lines : QStringList(), block.lines);
        else
            editor.addBlock(block.header, block.lines, after);
    }
    for (const ConfigBlock &block : before) {
        if (merged(block) && !now.contains(block.header))
            editor.removeBlock(block.header, block.lines);
    }
}

void insertInterfaceBlocks(Element &runningConfig, const std::vector<ConfigBlock> &blocks, const QStringList &portOrder)
{
    // The ports in order, as blocks: each new block goes after the block of the port before it.
    std::vector<ConfigBlock> order;
    for (const QString &port : portOrder)
        order.push_back({"interface " + port, {}});
    ConfigEditor editor{runningConfig, nullptr};
    for (const ConfigBlock &block : blocks) {
        if (editor.findBlock(block.header) < 0)
            editor.addBlock(block.header, block.lines, order);
    }
}

void removeInterfaceBlocks(Element &runningConfig, const QStringList &ports)
{
    ConfigEditor editor{runningConfig, nullptr};
    for (const QString &port : ports) {
        const QString header = configKey("interface " + port);
        for (int i = editor.count() - 1; i >= 0; --i) {
            const QString key = editor.key(i);
            if (editor.indented(i) || (key != header && !key.startsWith(header + '.')))
                continue;
            for (int end = editor.afterBlock(i) - 1; end >= i; --end)
                runningConfig.remove(editor.at(end));
        }
    }
}

namespace {

// Whether NetSim changed what a slot holds (design §6): it differs from what the slot held at import
// (or the previous save), and from what the file holds there.
bool slotChanged(const QString &now, const std::vector<QString> &was, const std::vector<QString> &file, int slot)
{
    const auto same = [&](const std::vector<QString> &other) {
        return size_t(slot) < other.size() ? now.compare(other[size_t(slot)], Qt::CaseInsensitive) == 0 : now.isEmpty();
    };
    return !same(was) && !same(file);
}

// The elements under `root` named `name`, depth first.
void collect(Element &root, QStringView name, std::vector<Element *> &found)
{
    for (const auto &child : root.children) {
        if (child->name == name)
            found.push_back(child.get());
        collect(*child, name, found);
    }
}

// Removes a device's DEVICE and every element that names it: its LINKs (by save reference, also
// those to devices NetSim does not show), its physical NODE, the geographic view's lines to it,
// the control panel items mounting it, the scenario PDUs from or to it and its external port
// settings (by name, unless another device has that name too).
void deleteDevice(Element &root, Element &device, const QString &ref)
{
    const Element *engine = device.child(u"ENGINE");
    const QString name = engine ? engine->textOf(u"NAME") : QString();
    const Element *workspace = device.child(u"WORKSPACE");
    const QString physical = workspace ? workspace->textOf(u"PHYSICAL") : QString();
    Element *network = root.child(u"NETWORK");
    if (Element *links = network ? network->child(u"LINKS") : nullptr) {
        for (Element *link : links->all(u"LINK")) {
            const Element *cable = link->child(u"CABLE");
            if (cable && (cable->textOf(u"FROM") == ref || cable->textOf(u"TO") == ref || cable->textOf(u"DCEDEV") == ref))
                links->remove(link);
        }
    }
    if (!physical.isEmpty()) {
        if (Element *workspaces = root.child(u"PHYSICALWORKSPACE")) {
            if (Element *node = nodeWithUuid(*workspaces, physical.section(',', -1).trimmed()); node && node->parent)
                node->parent->remove(node);
        }
        std::vector<Element *> lines;
        collect(root, u"GEOCONNECTIONITEM", lines);
        for (Element *line : lines) {
            if (line->parent && (line->textOf(u"PhysicalObject1") == physical || line->textOf(u"PhysicalObject2") == physical))
                line->parent->remove(line);
        }
        // An industrial control panel's items name the devices mounted on it by their NODE.
        const QString uuid = physical.section(',', -1).trimmed();
        std::vector<Element *> items;
        collect(root, u"ICP_ITEM", items);
        for (Element *item : items) {
            if (item->parent && !uuid.isEmpty() && (item->textOf(u"PO_UUID") == uuid || item->textOf(u"ID") == uuid))
                item->parent->remove(item);
        }
    }
    if (Element *scenarios = root.child(u"SCENARIOSET")) {
        for (Element *scenario : scenarios->all(u"SCENARIO")) {
            for (Element *pdu : scenario->all(u"PDU")) {
                const Element *destination = pdu->child(u"DESTINATION");
                if (pdu->textOf(u"SOURCE") == ref || (destination && destination->attribute(u"device") == ref))
                    scenario->remove(pdu);
            }
        }
    }
    if (device.parent)
        device.parent->remove(&device);
    Element *ports = root.child(u"EXT_PORT_MGR");
    const Element *devices = network ? network->child(u"DEVICES") : nullptr;
    if (!ports || name.isEmpty())
        return;
    if (devices) {
        for (const Element *other : devices->all(u"DEVICE")) {
            const Element *otherEngine = other->child(u"ENGINE");
            if (otherEngine && otherEngine->textOf(u"NAME") == name)
                return;
        }
    }
    for (Element *context : ports->all(u"CONTEXT")) {
        if (context->textOf(u"DEV_NAME").trimmed() == name)
            ports->remove(context);
    }
}

// Packet Tracer 9's colour for a cable in the geographic view.
QString cableColor(const OwnedLink &link)
{
    if (link.medium == u"eCopper")
        return link.cableType == u"eCrossOver" ? QStringLiteral("#f7990d") : QStringLiteral("#6ba72e");
    if (link.medium == u"eFiber")
        return QStringLiteral("#f7990d");
    if (link.medium == u"eSerial")
        return QStringLiteral("#1e59a5");
    return {};
}

// Writes cables that were removed, retyped or added since the snapshot.
struct CableWriter {
    const Topology &topology;
    PktDocument &document;
    QStringList &warnings;
    const QHash<int, QSet<int>> &leftOutSlots; // NetSim device id -> slots whose module the file does not have

    void warn(const QString &message)
    {
        if (!warnings.contains(message))
            warnings << message;
    }
    Element *links()
    {
        Element *network = document.root->child(u"NETWORK");
        if (!network)
            return nullptr;
        if (Element *existing = network->child(u"LINKS"))
            return existing;
        return &network->append(QStringLiteral("LINKS"));
    }

    void write()
    {
        QSet<int> current;
        for (const auto &link : topology.links()) {
            if (link->type != CableType::Wireless)
                current.insert(link->id);
        }
        // Removed first: a cable plugged back into the same ports is a new LINK of the same key.
        for (const int id : document.linkSnapshot.keys()) {
            if (current.contains(id))
                continue;
            if (Element *element = document.link(document.linkSnapshot.value(id).key); element && element->parent)
                element->parent->remove(element);
            document.linkSnapshot.remove(id);
            document.linkKey.remove(id);
        }
        for (const auto &link : topology.links()) {
            if (link->type == CableType::Wireless)
                continue;
            if (const auto was = document.linkSnapshot.constFind(link->id); was != document.linkSnapshot.constEnd())
                retype(*link, *was);
            else
                add(*link);
        }
    }

    QString where(const Link &link) const
    {
        return QString("%1 %2 and %3 %4").arg(link.a->device->name, link.a->name, link.b->device->name, link.b->name);
    }

    void retype(const Link &link, const OwnedLink &was)
    {
        OwnedLink now = ownedLink(link);
        if (now.medium == was.medium && now.cableType == was.cableType)
            return;
        Element *element = document.link(was.key);
        Element *cable = element ? element->child(u"CABLE") : nullptr;
        if (!cable || !element->child(u"TYPE")) {
            warn(QString("The cable between %1 is not in the file as NetSim read it; its new type is not saved").arg(where(link)));
            return; // the snapshot keeps the old type: reported again next time
        }
        element->child(u"TYPE")->text = now.medium;
        Element *type = cable->child(u"TYPE");
        if (now.cableType.isEmpty() && type)
            cable->remove(type);
        else if (!now.cableType.isEmpty())
            cable->setChildText(QStringLiteral("TYPE"), now.cableType);
        // The geographic view's colour follows the type unless someone picked another.
        if (Element *color = cable->child(u"GEO_VIEW_COLOR"); color && color->text == cableColor(was) && !cableColor(now).isEmpty())
            color->text = cableColor(now);
        now.key = was.key;
        document.linkSnapshot.insert(link.id, now);
    }

    void add(const Link &link)
    {
        const OwnedLink owned = ownedLink(link);
        const QString fromRef = document.deviceRef.value(link.a->device->id());
        const QString toRef = document.deviceRef.value(link.b->device->id());
        const Element *from = document.device(fromRef);
        const Element *to = document.device(toRef);
        if (!document.deviceRef.contains(link.a->device->id()) || !document.deviceRef.contains(link.b->device->id()))
            return; // a device left out of the file: its warning counts the cable
        const auto leftOut = [&](const Interface *end) { return leftOutSlots.value(end->device->id()).contains(end->slot); };
        if (leftOut(link.a) || leftOut(link.b))
            return; // a module left out of the file: its warning counts the cable
        if (!from || !to || link.type == CableType::Placeholder || owned.medium.isEmpty()) {
            warn(QString("The cable between %1 is not saved: NetSim cannot add it to the file").arg(where(link)));
            return;
        }
        Element *list = links();
        if (!list)
            return;
        const auto deviceAddress = [](const Element &device) {
            const Element *workspace = device.child(u"WORKSPACE");
            const Element *logical = workspace ? workspace->child(u"LOGICAL") : nullptr;
            const QString address = logical ? logical->textOf(u"DEV_ADDR") : QString();
            return address.isEmpty() ? QStringLiteral("0") : address;
        };
        // As Packet Tracer 9 writes a cable; the port addresses are its memory's, unknown here.
        Element &element = list->append(QStringLiteral("LINK"));
        element.append(QStringLiteral("TYPE"), owned.medium);
        Element &cable = element.append(QStringLiteral("CABLE"));
        cable.append(QStringLiteral("LENGTH"), QStringLiteral("1"));
        cable.append(QStringLiteral("FUNCTIONAL"), QStringLiteral("true"));
        cable.append(QStringLiteral("FROM"), fromRef);
        cable.append(QStringLiteral("PORT"), link.a->name);
        cable.append(QStringLiteral("TO"), toRef);
        cable.append(QStringLiteral("PORT"), link.b->name);
        cable.append(QStringLiteral("FROM_DEVICE_MEM_ADDR"), deviceAddress(*from));
        cable.append(QStringLiteral("TO_DEVICE_MEM_ADDR"), deviceAddress(*to));
        cable.append(QStringLiteral("FROM_PORT_MEM_ADDR"), QStringLiteral("0"));
        cable.append(QStringLiteral("TO_PORT_MEM_ADDR"), QStringLiteral("0"));
        cable.append(QStringLiteral("GEO_VIEW_COLOR"), cableColor(owned));
        cable.append(QStringLiteral("IS_MANAGED_IN_RACK_VIEW"), QStringLiteral("false"));
        if (!owned.cableType.isEmpty())
            cable.append(QStringLiteral("TYPE"), owned.cableType);
        if (link.type == CableType::Serial) {
            // NetSim's serial cables have no DCE end of their own: the first end is it.
            cable.append(QStringLiteral("DCEDEV"), fromRef);
            cable.append(QStringLiteral("DCEPORT"), link.a->name);
        }
        const PtLinkKey key{fromRef, link.a->name, toRef, link.b->name};
        document.linkKey.insert(link.id, key);
        OwnedLink stored = owned;
        stored.key = key;
        document.linkSnapshot.insert(link.id, stored);
    }
};

// "R1 (2911)", "Cloud0 (Cloud-PT)": the display name and the model as Packet Tracer names it.
QString deviceLabel(const Device &dev)
{
    QString model = dev.model().id;
    if (const auto *placeholder = dynamic_cast<const PlaceholderDevice *>(&dev))
        model = placeholder->ptModel.isEmpty() ? placeholder->ptType : placeholder->ptModel;
    return QString("%1 (%2)").arg(dev.name, model);
}

// The cables (not wireless links) plugged into a device.
int cablesOf(const Topology &topology, const Device &dev)
{
    int count = 0;
    for (const auto &link : topology.links()) {
        if (link->type != CableType::Wireless && (link->a->device == &dev || link->b->device == &dev))
            ++count;
    }
    return count;
}

// Design §10: a device without a usable template, and a placeholder, are left out with their cables.
QString noTemplateWarning(const Topology &topology, const Device &dev)
{
    const int cables = cablesOf(topology, dev);
    const QString what = cables == 0 ? QString("%1 was").arg(deviceLabel(dev))
                                     : QString("%1 and its %2 %3 were").arg(deviceLabel(dev)).arg(cables).arg(cables == 1 ? "cable" : "cables");
    return what + " left out of the saved file: NetSim has no Packet Tracer 9.0.1 template for this model yet.";
}
// Design §10: a module without a library copy is left out with the cables on its ports.
QString moduleLeftOutWarning(const Topology &topology, const Device &dev, int slot, const QString &module)
{
    int cables = 0;
    for (const auto &link : topology.links()) {
        const auto inSlot = [&](const Interface *end) { return end->device == &dev && end->slot == slot; };
        if (link->type != CableType::Wireless && (inSlot(link->a) || inSlot(link->b)))
            ++cables;
    }
    QString what = QString("%1: the %2 in slot %3").arg(dev.name, module, dev.model().moduleSlots[size_t(slot)].label);
    what = cables == 0 ? what + " was" : QString("%1 and its %2 %3 were").arg(what).arg(cables).arg(cables == 1 ? "cable" : "cables");
    return what + " left out of the saved file (the slot is empty there): NetSim has no Packet Tracer 9.0.1 copy of this module yet.";
}

// What NetSim owns of a device, as the file can hold it: the ports of modules left out of the file
// (`leftOut`: slot indices) and their configuration blocks are not there, and those slots are empty.
OwnedState ownedStateInFile(const Device &dev, const QSet<int> &leftOut)
{
    OwnedState state = ownedState(dev);
    if (leftOut.isEmpty())
        return state;
    QSet<QString> gone; // port names, as configKey spells them in a header
    for (const auto &iface : dev.interfaces()) {
        if (leftOut.contains(iface->slot) && !iface->isVirtual())
            gone.insert(configKey(iface->name));
    }
    state.ports.erase(std::remove_if(state.ports.begin(), state.ports.end(),
                                     [&](const OwnedPort &port) { return gone.contains(configKey(port.name)); }),
                      state.ports.end());
    const auto onGonePort = [&](const ConfigBlock &block) { // "interface P" and "interface P.<n>"
        const QString header = configKey(block.header);
        return header.startsWith(u"interface ") && gone.contains(header.mid(10).section('.', 0, 0));
    };
    state.config.erase(std::remove_if(state.config.begin(), state.config.end(), onGonePort), state.config.end());
    for (const int slot : leftOut) {
        if (size_t(slot) < state.modules.size())
            state.modules[size_t(slot)].clear();
    }
    return state;
}

QString placeholderWarning(const Device &dev)
{
    return deviceLabel(dev) + " and its cables were left out of the saved file: NetSim cannot create this device in "
                              "Packet Tracer files yet.";
}

// The source's consistency problems as they read once NetSim's renames (`names`: SAVE_REF_ID -> new
// name) are applied, so that a problem the file already had names its device as the result does.
QStringList problemsBefore(const Element &source, const QHash<QString, QString> &names)
{
    if (names.isEmpty())
        return ptConsistencyProblems(source);
    const std::unique_ptr<Element> copy = source.clone();
    Element *network = copy->child(u"NETWORK");
    Element *devices = network ? network->child(u"DEVICES") : nullptr;
    QHash<QString, QString> renamed;
    for (Element *device : devices ? devices->all(u"DEVICE") : std::vector<Element *>()) {
        Element *engine = device->child(u"ENGINE");
        Element *name = engine ? engine->child(u"NAME") : nullptr;
        const auto now = names.constFind(engine ? engine->textOf(u"SAVE_REF_ID") : QString());
        if (!name || now == names.constEnd())
            continue;
        renamed.insert(name->text, *now);
        name->text = *now;
        if (Element *node = physicalNodeOf(*copy, *device); node && node->child(u"NAME"))
            node->child(u"NAME")->text = *now;
    }
    renameExternalPorts(*copy, renamed);
    return ptConsistencyProblems(*copy);
}

} // namespace

PktExport exportPacketTracer(const Topology &topology, const PktDocument &source, int annotationCount,
                             PtTemplateLibrary *library, PtIds *ids)
{
    PktExport out;
    out.document = source.clone();
    PktDocument &document = *out.document;
    const auto refuse = [&out](const QString &error) {
        out.result = Result::fail(error);
        out.document.reset();
        out.xml.clear();
    };
    if (!document.root) {
        refuse("There is no Packet Tracer document to save into");
        return out;
    }
    // Devices deleted in NetSim, with everything naming them. Devices NetSim never showed (power
    // distribution devices) are not in deviceRef and stay.
    for (const int id : document.deviceRef.keys()) {
        if (topology.device(id))
            continue;
        const QString ref = document.deviceRef.value(id);
        if (Element *device = document.device(ref))
            deleteDevice(*document.root, *device, ref);
        document.deviceRef.remove(id);
        document.snapshot.remove(id);
    }

    // Structure: devices added in NetSim are cloned from their templates (design §3) and registered
    // with the template's values as their snapshot, so the value pass writes NetSim's over them.
    // What cannot be created is left out, with its cables, and warned about on every save.
    QStringList leftOut;
    std::optional<PtIds> ownIds;
    std::optional<PtTemplateCloner> cloner;
    bool libraryNeeded = false, libraryLoaded = false;
    for (const auto &dev : topology.devices()) {
        if (document.deviceRef.contains(dev->id()))
            continue;
        if (dev->kind() == DeviceKind::Placeholder) {
            leftOut << placeholderWarning(*dev);
            continue;
        }
        if (library && !libraryNeeded) {
            libraryNeeded = true;
            libraryLoaded = library->ensureLoaded();
        }
        Element *added = nullptr;
        if (libraryLoaded) {
            if (!cloner) {
                if (!ids)
                    ids = &ownIds.emplace(PtIds::randomSeed());
                cloner.emplace(*library, *ids);
            }
            added = cloner->addDevice(*document.root, dev->model().ptType, dev->model().id, dev->name);
        }
        const std::optional<OwnedState> snapshot = added ? snapshotPtDevice(*added, document.majorVersion) : std::nullopt;
        const QString ref = added ? added->child(u"ENGINE")->textOf(u"SAVE_REF_ID") : QString();
        if (!snapshot) {
            // A template NetSim would import as a placeholder is no usable template either.
            if (added)
                deleteDevice(*document.root, *added, ref);
            leftOut << noTemplateWarning(topology, *dev);
            continue;
        }
        document.deviceRef.insert(dev->id(), ref);
        document.snapshot.insert(dev->id(), *snapshot);
    }

    // Modules (design §6), on every device the file has: each slot NetSim changed gets the library's
    // copy of its new card, or is emptied (which needs no library, §8a). A module without a library
    // copy is left out: its slot is empty in the file, the cables on it are skipped, and the snapshot
    // records the empty slot, so every save warns again. A device whose cards changed is snapshotted
    // again from its element, so the value pass writes NetSim's values over the fresh cards.
    std::optional<PtModuleSwapper> swapper;
    QHash<int, QSet<int>> leftOutSlots; // NetSim device id -> slot indices
    for (const auto &dev : topology.devices()) {
        Element *device = document.device(document.deviceRef.value(dev->id()));
        const auto snapshot = document.snapshot.constFind(dev->id());
        Element *engine = device ? device->child(u"ENGINE") : nullptr;
        if (!engine || snapshot == document.snapshot.constEnd())
            continue;
        const std::vector<QString> was = snapshot->modules;
        const std::vector<QString> file = ptFittedModules(*engine);
        bool swapped = false;
        for (int slot = 0; slot < dev->model().slotCount(); ++slot) {
            const QString now = dev->slotContent(slot);
            if (!slotChanged(now, was, file, slot))
                continue;
            if (!swapper) {
                if (!ids)
                    ids = &ownIds.emplace(PtIds::randomSeed());
                // One per save: its first fit reserves the document's values in `ids`.
                swapper.emplace(library, *ids);
            }
            if (!now.isEmpty() && library && !libraryNeeded) {
                libraryNeeded = true;
                libraryLoaded = library->ensureLoaded();
            }
            // The file's removable slots are NetSim's only where it lists as many; a tree NetSim could
            // not lay out at import keeps what it holds.
            if (int(file.size()) != dev->model().slotCount()) {
                if (!now.isEmpty()) {
                    leftOutSlots[dev->id()].insert(slot);
                    leftOut << moduleLeftOutWarning(topology, *dev, slot, now);
                }
                continue;
            }
            const bool fitted = !now.isEmpty() && libraryLoaded && swapper->swap(*document.root, *device, slot, now);
            if (!fitted)
                swapper->swap(*document.root, *device, slot, QString()); // emptied, or a module without a copy
            if (!fitted && !now.isEmpty()) {
                leftOutSlots[dev->id()].insert(slot);
                leftOut << moduleLeftOutWarning(topology, *dev, slot, now);
            }
            swapped = true;
        }
        if (swapped) {
            if (const std::optional<OwnedState> fresh = snapshotPtDevice(*device, document.majorVersion))
                document.snapshot.insert(dev->id(), *fresh);
        }
    }
    out.warnings << leftOut;

    // Values: everything NetSim owns, written where it differs from the snapshot.
    QHash<QString, QString> renamed;     // old ENGINE/NAME -> new
    QHash<QString, QString> renamedRefs; // SAVE_REF_ID -> new name
    for (const auto &dev : topology.devices()) {
        const auto snapshot = document.snapshot.constFind(dev->id());
        const QString ref = document.deviceRef.value(dev->id());
        Element *device = document.device(ref);
        if (snapshot == document.snapshot.constEnd() || !device)
            continue; // a device the file does not have: nothing to update
        const OwnedState after = ownedStateInFile(*dev, leftOutSlots.value(dev->id()));
        DeviceWriter writer{*document.root, *device, *dev, *snapshot, after, out.warnings, renamed};
        writer.write();
        if (writer.stored.name != snapshot->name)
            renamedRefs.insert(ref, writer.stored.name);
        document.snapshot.insert(dev->id(), writer.stored);
    }
    CableWriter{topology, document, out.warnings, leftOutSlots}.write();
    renameExternalPorts(*document.root, renamed);
    if (annotationCount == 1)
        out.warnings << QStringLiteral("1 box or text note is not saved in Packet Tracer files yet; it will be missing "
                                       "when the file is opened again.");
    else if (annotationCount > 1)
        out.warnings << QString("%1 boxes and text notes are not saved in Packet Tracer files yet; they will be missing "
                                "when the file is opened again.").arg(annotationCount);
    if (library) {
        out.warnings << library->takeProblems();
        if (libraryNeeded && !libraryLoaded)
            out.warnings << QString("NetSim's device templates are missing (looked in %1); reinstalling NetSim restores them.")
                                .arg(QDir::toNativeSeparators(library->folders().join(", ")));
    }

    // Only problems the source did not have already stop the save (design §10).
    const QStringList existing = problemsBefore(*source.root, renamedRefs);
    for (const QString &problem : ptConsistencyProblems(*document.root)) {
        if (!existing.contains(problem)) {
            refuse(QString("NetSim could not build a valid Packet Tracer file (%1). Nothing was saved. Please report this.").arg(problem));
            return out;
        }
    }
    out.xml = ptxml::write(*document.root);
    return out;
}

PktExport exportPacketTracerFromScratch(const Topology &topology, int annotationCount, PtTemplateLibrary *library, PtIds *ids)
{
    const std::unique_ptr<PktDocument> base = library ? library->baseDocument() : nullptr;
    if (!base) {
        PktExport out;
        out.result = Result::fail("NetSim's blank Packet Tracer document is missing, so this network cannot be saved. "
                                  "Reinstalling NetSim restores it.");
        return out;
    }
    return exportPacketTracer(topology, *base, annotationCount, library, ids);
}

} // namespace sim
