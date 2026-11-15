#include "core/pktexport.h"

#include "core/pktports.h"
#include "core/topology.h"

#include <QHash>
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

// Writes the values of one device that differ from its snapshot into its DEVICE element.
struct DeviceWriter {
    Element &root;
    Element &device;
    const Device &dev;
    const OwnedState &before;
    const OwnedState &after;
    QStringList &warnings;

    // An element NetSim owns is written where the file has it; a file without it gets nothing
    // made up, and the user is told.
    void set(Element *parent, QStringView child, const QString &value, const QString &what)
    {
        Element *leaf = parent ? parent->child(child) : nullptr;
        if (leaf)
            leaf->text = value;
        else
            warn(QString("%1: the file has no place for %2; that change is not saved").arg(dev.name, what));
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
        if (after.hostname != before.hostname && !after.hostname.isEmpty())
            set(engine, u"SYS_NAME", after.hostname, "the hostname");
        writePosition();
        writePorts(*engine);
        writeVlans(*engine);
    }

    void writeName(Element &engine)
    {
        if (after.name == before.name)
            return;
        const QString old = engine.textOf(u"NAME");
        set(&engine, u"NAME", after.name, "the name");
        // The device's place in the physical workspace carries its name too.
        const Element *workspace = device.child(u"WORKSPACE");
        const QString path = workspace ? workspace->textOf(u"PHYSICAL") : QString();
        Element *physical = root.child(u"PHYSICALWORKSPACE");
        if (!path.isEmpty() && physical) {
            if (Element *node = nodeWithUuid(*physical, path.section(',', -1).trimmed()))
                set(node, u"NAME", after.name, "the name");
        }
        if (Element *ports = root.child(u"EXT_PORT_MGR"); ports && !old.isEmpty()) {
            for (Element *context : ports->all(u"CONTEXT")) {
                if (Element *name = context->child(u"DEV_NAME"); name && name->text.trimmed() == old)
                    name->text = after.name;
            }
        }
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
        if (!cluster.isEmpty() && (!rootCluster || cluster != rootCluster->textOf(u"CLUSTERID")))
            return;
        if (after.x != before.x)
            set(logical, u"X", positionText(after.x), "the position");
        if (after.y != before.y)
            set(logical, u"Y", positionText(after.y), "the position");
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
        for (const OwnedPort &now : after.ports) {
            const OwnedPort *was = previous.value(now.name);
            if (!was)
                continue; // a port the file did not have (module changes are refused elsewhere)
            Element *port = elements.value(now.name);
            const QString what = now.name + "'s settings";
            const auto field = [&](QStringView name, const QString &value) { set(port, name, value, what); };
            if (now.dhcp != was->dhcp)
                field(u"PORT_DHCP_ENABLE", boolText(now.dhcp));
            // A DHCP computer keeps whatever address fields the file had.
            if (!now.dhcp) {
                if (now.ip != was->ip)
                    field(u"IP", now.ip);
                if (now.subnet != was->subnet)
                    field(u"SUBNET", now.subnet);
                if (now.gateway != was->gateway) {
                    field(u"PORT_GATEWAY", now.gateway);
                    if (computer)
                        set(&engine, u"GATEWAY", now.gateway, "the gateway");
                }
            }
            if (now.power != was->power)
                field(u"POWER", boolText(now.power));
            if (now.description != was->description)
                field(u"DESCRIPTION", now.description);
            if (now.clockRateSet != was->clockRateSet)
                field(u"CLOCKRATEFLAG", boolText(now.clockRateSet));
            if (now.clockRateSet && (!was->clockRateSet || now.clockRate != was->clockRate))
                field(u"CLOCKRATE", QString::number(now.clockRate));
        }
    }

    void writeVlans(Element &engine)
    {
        if (after.vlans == before.vlans)
            return;
        Element *database = engine.child(u"VLANS");
        if (!database) {
            warn(QString("%1: the file has no VLAN database; VLAN changes are not saved").arg(dev.name));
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

PktExport exportPacketTracer(const Topology &topology, const PktDocument &source)
{
    PktExport out;
    out.document = source.clone();
    PktDocument &document = *out.document;
    if (!document.root) {
        out.result = Result::fail("There is no Packet Tracer document to save into");
        return out;
    }
    for (const auto &dev : topology.devices()) {
        const auto snapshot = document.snapshot.constFind(dev->id());
        Element *device = document.device(document.deviceRef.value(dev->id()));
        if (snapshot == document.snapshot.constEnd() || !device)
            continue; // a device the file does not have: nothing to update
        const OwnedState after = ownedState(*dev);
        DeviceWriter{*document.root, *device, *dev, *snapshot, after, out.warnings}.write();
        document.snapshot.insert(dev->id(), after);
    }
    out.xml = ptxml::write(*document.root);
    return out;
}

} // namespace sim
