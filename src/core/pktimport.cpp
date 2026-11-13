#include "core/pktimport.h"

#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/pktfile.h"

#include <QHash>
#include <QRegularExpression>
#include <QSet>
#include <QXmlStreamReader>
#include <memory>

namespace sim {

namespace {

// ---- a minimal XML tree (QtCore has a stream reader but no DOM) ----
struct Node {
    QString name;
    QHash<QString, QString> attributes;
    QString text;
    std::vector<std::unique_ptr<Node>> children;

    const Node *child(const QString &childName) const
    {
        for (const auto &c : children) {
            if (c->name == childName)
                return c.get();
        }
        return nullptr;
    }
    std::vector<const Node *> all(const QString &childName) const
    {
        std::vector<const Node *> result;
        for (const auto &c : children) {
            if (c->name == childName)
                result.push_back(c.get());
        }
        return result;
    }
    QString textOf(const QString &childName) const
    {
        const Node *c = child(childName);
        return c ? c->text.trimmed() : QString();
    }
    // First descendant with this name, depth first.
    const Node *find(const QString &descendant) const
    {
        for (const auto &c : children) {
            if (c->name == descendant)
                return c.get();
            if (const Node *deeper = c->find(descendant))
                return deeper;
        }
        return nullptr;
    }
};

std::unique_ptr<Node> parseXml(const QByteArray &xml, QString *error)
{
    QXmlStreamReader reader(xml);
    auto root = std::make_unique<Node>();
    std::vector<Node *> stack{root.get()};
    while (!reader.atEnd()) {
        switch (reader.readNext()) {
        case QXmlStreamReader::StartElement: {
            auto node = std::make_unique<Node>();
            node->name = reader.name().toString();
            for (const QXmlStreamAttribute &a : reader.attributes())
                node->attributes.insert(a.name().toString(), a.value().toString());
            Node *raw = node.get();
            stack.back()->children.push_back(std::move(node));
            stack.push_back(raw);
            break;
        }
        case QXmlStreamReader::EndElement:
            if (stack.size() > 1)
                stack.pop_back();
            break;
        case QXmlStreamReader::Characters:
            stack.back()->text += reader.text();
            break;
        default:
            break;
        }
    }
    if (reader.hasError()) {
        *error = reader.errorString();
        return nullptr;
    }
    return root;
}

// Packet Tracer draws devices smaller and closer together than we do; spreading the
// layout out keeps the interface labels readable while preserving its shape.
constexpr double kPositionScale = 1.5;

// ---- import ----
struct Importer {
    Topology &t;
    QStringList warnings;
    QSet<QString> warned;
    QHash<QString, Device *> byReference; // SAVE_REF_ID -> device

    void warn(const QString &message)
    {
        if (!warned.contains(message)) {
            warned.insert(message);
            warnings << message;
        }
    }

    // Hostnames here are one word starting with a letter; Packet Tracer allows anything.
    QString uniqueHostname(QString name, const QString &fallback, const Device *self)
    {
        name.replace(QRegularExpression("[^A-Za-z0-9_-]"), "-");
        if (name.isEmpty() || !name.at(0).isLetter())
            name.prepend(fallback);
        name.truncate(63);
        QString candidate = name;
        for (int n = 2;; ++n) {
            bool taken = false;
            for (const auto &dev : t.devices()) // `self` still carries its automatic name
                taken = taken || (dev.get() != self && dev->hostname.compare(candidate, Qt::CaseInsensitive) == 0);
            if (!taken)
                return candidate;
            candidate = QString("%1-%2").arg(name).arg(n);
        }
    }

    // The port, fitting a module if that is what provides it.
    Interface *port(Device &dev, const QString &name)
    {
        if (Interface *iface = dev.interface(name))
            return iface;
        const DeviceModel &model = dev.model();
        for (int n = 0; n < model.slotCount; ++n) {
            const int slot = model.firstSlot + n;
            if (!dev.moduleInSlot(slot).isEmpty())
                continue;
            for (const ModuleSpec *module : modulesFor(model)) {
                for (const PortSpec &spec : module->ports) {
                    if (spec.name.arg(slot).compare(name, Qt::CaseInsensitive) == 0 && t.setModule(dev, slot, module->id))
                        return dev.interface(name);
                }
            }
        }
        return nullptr;
    }

    // Interface names a device must have: from its configuration and from the cables.
    static QStringList configuredInterfaces(const Node &engine)
    {
        QStringList names;
        if (const Node *config = engine.child("RUNNINGCONFIG")) {
            for (const Node *line : config->all("LINE")) {
                if (line->text.startsWith("interface "))
                    names << line->text.mid(10).trimmed();
            }
        }
        return names;
    }

    const DeviceModel *chooseModel(const QString &type, const QString &modelName, const QStringList &neededPorts)
    {
        if (const DeviceModel *exact = findModel(modelName))
            return exact;
        const QString kind = type.toLower();
        std::optional<DeviceKind> wanted;
        if (kind == "pc")
            return findModel("PC-PT");
        if (kind == "laptop")
            return findModel("Laptop-PT");
        if (kind == "server")
            return findModel("Server-PT");
        if (kind == "hub")
            wanted = DeviceKind::Hub;
        else if (kind == "switch")
            wanted = DeviceKind::Switch;
        else if (kind == "multilayerswitch")
            wanted = DeviceKind::MultilayerSwitch;
        else if (kind == "router")
            wanted = DeviceKind::Router;
        if (!wanted)
            return nullptr;
        // An unknown model of a known family: the first of ours that has the ports in use.
        const DeviceModel *fallback = nullptr;
        for (const DeviceModel &candidate : deviceModels()) {
            if (candidate.kind != *wanted)
                continue;
            if (!fallback)
                fallback = &candidate;
            bool hasAll = true;
            for (const QString &needed : neededPorts) {
                bool found = false;
                for (const PortSpec &p : candidate.ports)
                    found = found || p.name.compare(needed, Qt::CaseInsensitive) == 0;
                hasAll = hasAll && (found || needed.contains('.') || needed.startsWith("Vlan"));
            }
            if (hasAll)
                return &candidate;
        }
        return fallback;
    }

    void importDevice(const Node &device, const QHash<QString, QStringList> &cabledPorts)
    {
        const Node *engine = device.child("ENGINE");
        if (!engine)
            return;
        const Node *typeNode = engine->child("TYPE");
        const QString type = typeNode ? typeNode->text.trimmed() : QString();
        const QString modelName = typeNode ? typeNode->attributes.value("model") : QString();
        const QString name = engine->textOf("NAME");
        const QString reference = engine->textOf("SAVE_REF_ID");
        if (type == "Power Distribution Device")
            return; // rack furniture Packet Tracer adds by itself

        QStringList needed = configuredInterfaces(*engine) + cabledPorts.value(reference);
        const DeviceModel *model = chooseModel(type, modelName, needed);
        if (!model) {
            warn(QString("%1 was skipped: device type \"%2\" is not supported yet").arg(name, type));
            return;
        }
        if (!findModel(modelName) && !modelName.isEmpty() && model->kind != DeviceKind::Pc)
            warn(QString("%1 is a %2, which is not in the catalog; imported as %3").arg(name, modelName, model->displayName));

        double x = 0, y = 0;
        if (const Node *workspace = device.child("WORKSPACE")) {
            if (const Node *logical = workspace->child("LOGICAL")) {
                x = logical->textOf("X").toDouble() * kPositionScale;
                y = logical->textOf("Y").toDouble() * kPositionScale;
            }
        }
        Device *dev = t.addDevice(*model, x, y);
        dev->hostname = uniqueHostname(name, model->hostnamePrefix, dev);
        if (!reference.isEmpty())
            byReference.insert(reference, dev);

        if (dev->kind() == DeviceKind::Pc)
            importHost(*static_cast<Pc *>(dev), *engine);
        else if (engine->child("RUNNINGCONFIG"))
            importConfig(*dev, *engine->child("RUNNINGCONFIG"));
    }

    void importHost(Pc &pc, const Node &engine)
    {
        const Node *module = engine.child("MODULE");
        const Node *portNode = module ? module->find("PORT") : nullptr;
        if (!portNode)
            return;
        if (portNode->textOf("PORT_DHCP_ENABLE") == "true") {
            warn(QString("%1 gets its address by DHCP, which is not supported yet; it has no address").arg(pc.hostname));
            return;
        }
        const QString ipText = portNode->textOf("IP");
        if (!ipText.isEmpty()) {
            const auto address = Ipv4Address::parse(ipText);
            const auto mask = Ipv4Address::parse(portNode->textOf("SUBNET"));
            const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
            if (!address || !prefix || !pc.setAddress(*address, *prefix))
                warn(QString("%1: address %2 %3 could not be applied").arg(pc.hostname, ipText, portNode->textOf("SUBNET")));
        }
        QString gateway = engine.textOf("GATEWAY");
        if (gateway.isEmpty())
            gateway = portNode->textOf("PORT_GATEWAY");
        if (!gateway.isEmpty() && gateway != "0.0.0.0") {
            const auto address = Ipv4Address::parse(gateway);
            if (!address || !pc.setGateway(*address))
                warn(QString("%1: gateway %2 could not be applied").arg(pc.hostname, gateway));
        }
    }

    // Configuration lines we understand are applied; features we do not have are named
    // once per device; boilerplate is ignored.
    void noteUnsupported(const Device &dev, const QString &line)
    {
        static const std::vector<std::pair<QString, QString>> features = {
            {"router ", "dynamic routing"},
            {"ip nat", "NAT"},
            {" ip nat", "NAT"},
            {"access-list", "access lists"},
            {"ip access-list", "access lists"},
            {" ip access-group", "access lists"},
            {"ip dhcp pool", "the DHCP server"},
            {" ip helper-address", "DHCP relay"},
            {" switchport access vlan", "VLANs"},
            {" switchport mode trunk", "VLAN trunks"},
            {" switchport trunk", "VLAN trunks"},
            {" encapsulation dot1q", "VLAN subinterfaces"},
            {" channel-group", "EtherChannel"},
            {" ipv6 address", "IPv6"},
            {"ipv6 route", "IPv6"},
            {"ipv6 unicast-routing", "IPv6"},
            {" standby", "HSRP"},
        };
        const QString lower = line.toLower();
        for (const auto &[prefix, feature] : features) {
            if (lower.startsWith(prefix)) {
                if (prefix == " switchport access vlan" && lower.trimmed() == "switchport access vlan 1")
                    return; // the default VLAN is what we have
                warn(QString("%1 uses %2, which is not supported yet and was ignored").arg(dev.hostname, feature));
                return;
            }
        }
    }

    void importConfig(Device &dev, const Node &config)
    {
        Router *router = dynamic_cast<Router *>(&dev);
        auto *mls = dynamic_cast<MultilayerSwitch *>(&dev);

        struct Block {
            QString name;
            QStringList lines;
        };
        std::vector<Block> blocks;
        QStringList globals;
        Block *current = nullptr;
        for (const Node *lineNode : config.all("LINE")) {
            const QString &line = lineNode->text;
            if (line.startsWith("interface ")) {
                blocks.push_back({line.mid(10).trimmed(), {}});
                current = &blocks.back();
            } else if (current && line.startsWith(' ')) {
                current->lines << line;
            } else {
                current = nullptr;
                globals << line;
            }
        }

        if (mls)
            mls->setIpRouting(globals.contains("ip routing"));

        for (const Block &block : blocks) {
            if (block.name.contains('.')) {
                warn(QString("%1 uses VLAN subinterfaces, which is not supported yet and was ignored").arg(dev.hostname));
                continue;
            }
            const bool isVlanInterface = block.name.startsWith("Vlan", Qt::CaseInsensitive);
            Interface *iface = isVlanInterface ? nullptr : port(dev, block.name);
            if (!iface) {
                const bool configured = block.lines.filter(QRegularExpression("^ ip address \\d")).size() > 0;
                if (isVlanInterface && configured)
                    warn(QString("%1 has a management address on %2, which is not supported yet and was ignored")
                             .arg(dev.hostname, block.name));
                else if (!isVlanInterface)
                    warn(QString("%1: interface %2 does not exist on a %3 and was ignored")
                             .arg(dev.hostname, block.name, dev.model().displayName));
                continue;
            }
            // Packet Tracer lists "shutdown" for disabled interfaces; no line means enabled.
            bool shutdown = false, routed = false;
            QString addressLine, description;
            quint32 clockRate = 0;
            for (const QString &line : block.lines) {
                const QString l = line.trimmed();
                if (l == "shutdown")
                    shutdown = true;
                else if (l == "no switchport")
                    routed = true;
                else if (l.startsWith("ip address "))
                    addressLine = l.mid(11);
                else if (l.startsWith("description "))
                    description = l.mid(12);
                else if (l.startsWith("clock rate "))
                    clockRate = l.mid(11).toUInt();
                else
                    noteUnsupported(dev, line);
            }
            iface->adminUp = !shutdown;
            iface->description = description;
            iface->clockRate = clockRate;
            if (mls)
                mls->setSwitchport(*iface, !routed);
            if (!addressLine.isEmpty()) {
                const QStringList parts = addressLine.split(' ', Qt::SkipEmptyParts);
                const auto address = parts.size() >= 2 ? Ipv4Address::parse(parts[0]) : std::nullopt;
                const auto mask = parts.size() >= 2 ? Ipv4Address::parse(parts[1]) : std::nullopt;
                const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
                const Result set = router && address && prefix ? router->setInterfaceAddress(*iface, *address, *prefix)
                                                               : Result::fail("not applicable");
                if (!set) {
                    if (addressLine == "dhcp")
                        warn(QString("%1 %2 gets its address by DHCP, which is not supported yet").arg(dev.hostname, block.name));
                    else
                        warn(QString("%1: address \"%2\" on %3 could not be applied").arg(dev.hostname, addressLine, block.name));
                }
            }
        }

        for (const QString &line : globals) {
            if (line.startsWith("ip route ")) {
                const QStringList parts = line.mid(9).split(' ', Qt::SkipEmptyParts);
                const auto network = parts.size() >= 3 ? Ipv4Address::parse(parts[0]) : std::nullopt;
                const auto mask = parts.size() >= 3 ? Ipv4Address::parse(parts[1]) : std::nullopt;
                const auto nextHop = parts.size() >= 3 ? Ipv4Address::parse(parts[2]) : std::nullopt;
                const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
                if (!router || !network || !prefix || !nextHop
                    || !router->addStaticRoute(Ipv4Network(*network, *prefix), *nextHop))
                    warn(QString("%1: route \"%2\" could not be imported (only routes via a next-hop address are supported)")
                             .arg(dev.hostname, line.trimmed()));
            } else {
                noteUnsupported(dev, line);
            }
        }
    }

    void importLink(const Node &link)
    {
        const Node *cable = link.child("CABLE");
        if (!cable)
            return;
        Device *from = byReference.value(cable->textOf("FROM"));
        Device *to = byReference.value(cable->textOf("TO"));
        const auto ports = cable->all("PORT");
        if (!from || !to || ports.size() != 2)
            return; // an end is a device we skipped (already reported)
        const QString medium = link.textOf("TYPE");
        const QString kind = cable->textOf("TYPE");
        const QString where = QString("%1 %2 and %3 %4").arg(from->hostname, ports[0]->text.trimmed(), to->hostname, ports[1]->text.trimmed());

        std::optional<CableType> type;
        if (medium == "eCopper")
            type = kind == "eCrossOver" ? CableType::CopperCross : CableType::CopperStraight;
        else if (medium == "eFiber")
            type = CableType::Fiber;
        else if (medium == "eSerial")
            type = CableType::Serial;
        else {
            QString label = medium.mid(1); // "eConsole" -> "Console"
            warn(QString("The %1 cable between %2 was not imported").arg(label.toLower(), where));
            return;
        }
        Interface *a = port(*from, ports[0]->text.trimmed());
        Interface *b = port(*to, ports[1]->text.trimmed());
        if (!a || !b) {
            warn(QString("The cable between %1 was not imported: a port does not exist on our model").arg(where));
            return;
        }
        if (t.connect(*a, *b, type))
            return;
        // Our port may be of another medium than Packet Tracer's: fall back to whatever fits.
        if (const Result fallback = t.connect(*a, *b); !fallback)
            warn(QString("The cable between %1 was not imported: %2").arg(where, fallback.error));
    }

    Result run(const Node &root)
    {
        const Node *document = root.child("PACKETTRACER5");
        const Node *network = document ? document->child("NETWORK") : nullptr;
        const Node *devices = network ? network->child("DEVICES") : nullptr;
        if (!devices)
            return Result::fail("The file does not contain a Packet Tracer network");

        // Ports that cables plug into, per device, so unknown models can be matched.
        QHash<QString, QStringList> cabledPorts;
        const Node *links = network->child("LINKS");
        if (links) {
            for (const Node *link : links->all("LINK")) {
                const Node *cable = link->child("CABLE");
                const auto ports = cable ? cable->all("PORT") : std::vector<const Node *>();
                if (ports.size() == 2) {
                    cabledPorts[cable->textOf("FROM")] << ports[0]->text.trimmed();
                    cabledPorts[cable->textOf("TO")] << ports[1]->text.trimmed();
                }
            }
        }
        for (const Node *device : devices->all("DEVICE"))
            importDevice(*device, cabledPorts);
        if (links) {
            for (const Node *link : links->all("LINK"))
                importLink(*link);
        }

        int drawings = 0;
        for (const char *shapes : {"LINES", "RECTANGLES", "ELLIPSES", "POLYGONS"}) {
            if (const Node *group = document->child(shapes))
                drawings += int(group->children.size());
        }
        if (drawings > 0)
            warn(QString("%1 drawing(s) on the workspace were not imported").arg(drawings));
        return Result::success();
    }
};

} // namespace

PktImport importPacketTracerXml(const QByteArray &xml, Topology &target)
{
    PktImport outcome;
    QString parseError;
    const std::unique_ptr<Node> root = parseXml(xml, &parseError);
    if (!root) {
        outcome.result = Result::fail("The Packet Tracer file is damaged: " + parseError);
        return outcome;
    }
    if (const Node *document = root->child("PACKETTRACER5"))
        outcome.packetTracerVersion = document->textOf("VERSION");
    {
        // Dry run, so that a file we cannot use leaves the open network alone.
        Topology scratch;
        Importer check{scratch, {}, {}, {}};
        outcome.result = check.run(*root);
        if (!outcome.result)
            return outcome;
    }
    const auto notify = std::move(target.onChanged);
    target.onChanged = nullptr; // one notification for the whole import
    target.clear();
    Importer importer{target, {}, {}, {}};
    outcome.result = importer.run(*root);
    outcome.warnings = importer.warnings;
    target.onChanged = notify;
    target.notifyChanged();
    return outcome;
}

PktImport importPacketTracerFile(const QByteArray &file, Topology &target)
{
    QByteArray xml;
    const Result decoded = decodePktFile(file, &xml);
    if (!decoded) {
        PktImport outcome;
        outcome.result = decoded;
        return outcome;
    }
    return importPacketTracerXml(xml, target);
}

} // namespace sim
