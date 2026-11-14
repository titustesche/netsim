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
            importConfig(*dev, *engine->child("RUNNINGCONFIG"), engine->child("VLANS"));
    }

    void importHost(Pc &pc, const Node &engine)
    {
        const Node *module = engine.child("MODULE");
        const Node *portNode = module ? module->find("PORT") : nullptr;
        if (!portNode)
            return;
        if (portNode->textOf("PORT_DHCP_ENABLE") == "true") {
            pc.setDhcpEnabled(true); // asks for its address once it is cabled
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
            {" channel-group", "EtherChannel"},
            {" ipv6 address", "IPv6"},
            {"ipv6 route", "IPv6"},
            {"ipv6 unicast-routing", "IPv6"},
            {" standby", "HSRP"},
        };
        const QString lower = line.toLower();
        for (const auto &[prefix, feature] : features) {
            if (lower.startsWith(prefix)) {
                warn(QString("%1 uses %2, which is not supported yet and was ignored").arg(dev.hostname, feature));
                return;
            }
        }
    }

    // "10,20,30-35" -> set; "all" or anything unparsable -> empty (all VLANs).
    static QSet<int> parseVlanList(const QString &text)
    {
        QSet<int> vlans;
        if (text.compare("all", Qt::CaseInsensitive) == 0)
            return vlans;
        for (const QString &part : text.split(',', Qt::SkipEmptyParts)) {
            bool okFirst = false, okLast = true;
            const int first = part.section('-', 0, 0).toInt(&okFirst);
            const int last = part.contains('-') ? part.section('-', 1, 1).toInt(&okLast) : first;
            if (!okFirst || !okLast || first < 1 || last > 4094 || last < first)
                return {};
            for (int v = first; v <= last; ++v)
                vlans.insert(v);
        }
        return vlans;
    }

    void importConfig(Device &dev, const Node &config, const Node *vlanDatabase)
    {
        Router *router = dynamic_cast<Router *>(&dev);          // routers and switches
        auto *sw = dynamic_cast<MultilayerSwitch *>(&dev);      // layer 2 and layer 3 switches
        const bool layer3 = dev.kind() == DeviceKind::Router || (sw && sw->isLayer3());

        // VLAN database (kept outside the running-config on real switches).
        if (sw && vlanDatabase) {
            for (const Node *vlan : vlanDatabase->all("VLAN")) {
                const int number = vlan->attributes.value("number").toInt();
                if (number >= 2 && number <= 1001) // 1002-1005 are legacy defaults nobody uses
                    sw->createVlan(number, vlan->attributes.value("name"));
            }
        }

        struct Block {
            QString name;
            QStringList lines;
        };
        std::vector<Block> blocks;
        QStringList globals;
        Block *current = nullptr;
        int vlanBlock = 0;
        for (const Node *lineNode : config.all("LINE")) {
            const QString &line = lineNode->text;
            if (line.startsWith("interface ")) {
                blocks.push_back({line.mid(10).trimmed(), {}});
                current = &blocks.back();
                vlanBlock = 0;
            } else if (current && line.startsWith(' ')) {
                current->lines << line;
            } else if (sw && line.startsWith("vlan ") && line.mid(5).trimmed().toInt() > 0) {
                current = nullptr;
                vlanBlock = line.mid(5).trimmed().toInt();
                sw->createVlan(vlanBlock);
            } else if (sw && vlanBlock > 0 && line.startsWith(" name ")) {
                sw->createVlan(vlanBlock, line.mid(6).trimmed());
            } else {
                current = nullptr;
                if (!line.startsWith(' '))
                    vlanBlock = 0;
                globals << line;
            }
        }

        if (sw && sw->isLayer3())
            sw->setIpRouting(globals.contains("ip routing"));

        for (const Block &block : blocks) {
            // The interface, creating virtual ones (and fitting modules) as needed.
            Interface *iface = nullptr;
            if (block.name.startsWith("Vlan", Qt::CaseInsensitive)) {
                // Every switch lists an unconfigured, shut down Vlan1: only keep it if it is used.
                const bool configured = block.lines.filter(QRegularExpression("^ ip address \\d")).size() > 0;
                if (sw && configured)
                    sw->createVlanInterface(block.name.mid(4).toInt(), &iface);
                if (!iface)
                    continue;
            } else if (block.name.contains('.')) {
                Interface *parent = port(dev, block.name.section('.', 0, 0));
                if (parent && router)
                    router->addSubinterface(*parent, block.name.section('.', 1, 1).toInt(), &iface);
            } else {
                iface = port(dev, block.name);
            }
            if (!iface) {
                warn(QString("%1: interface %2 does not exist on a %3 and was ignored")
                         .arg(dev.hostname, block.name, dev.model().displayName));
                continue;
            }

            // Packet Tracer lists "shutdown" for disabled interfaces; no line means enabled.
            bool shutdown = false, routed = false, trunk = false;
            QString addressLine, description, helper;
            quint32 clockRate = 0;
            int accessVlan = 1, nativeVlan = 1, dot1q = 0;
            bool dot1qNative = false;
            QSet<int> allowed;
            for (const QString &line : block.lines) {
                const QString l = line.trimmed();
                const QString lower = l.toLower();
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
                else if (lower.startsWith("ip helper-address "))
                    helper = l.mid(18).trimmed();
                else if (lower.startsWith("switchport access vlan "))
                    accessVlan = l.mid(23).toInt();
                else if (lower == "switchport mode trunk")
                    trunk = true;
                else if (lower.startsWith("switchport trunk native vlan "))
                    nativeVlan = l.mid(29).toInt();
                else if (lower.startsWith("switchport trunk allowed vlan "))
                    allowed = parseVlanList(l.mid(30).trimmed());
                else if (lower.startsWith("encapsulation dot1q ")) {
                    const QStringList parts = l.mid(20).split(' ', Qt::SkipEmptyParts);
                    dot1q = parts.value(0).toInt();
                    dot1qNative = parts.value(1).toLower() == "native";
                } else if (lower == "switchport mode access" || lower.startsWith("switchport trunk encapsulation")
                           || lower == "switchport" || lower == "switchport nonegotiate") {
                    // nothing to do: the default, or implied by what we support
                } else {
                    noteUnsupported(dev, line);
                }
            }
            iface->adminUp = !shutdown;
            iface->description = description;
            iface->clockRate = clockRate;
            if (!helper.isEmpty()) {
                const auto server = Ipv4Address::parse(helper);
                if (router && server && !iface->switchport)
                    router->setHelperAddress(*iface, *server);
                else
                    warn(QString("%1: DHCP relay \"%2\" on %3 could not be applied").arg(dev.hostname, helper, block.name));
            }
            if (sw && !iface->isVirtual()) {
                if (routed)
                    sw->setSwitchport(*iface, false);
                if (iface->switchport) {
                    if (MultilayerSwitch::validVlanId(accessVlan))
                        sw->setAccessVlan(*iface, accessVlan);
                    if (MultilayerSwitch::validVlanId(nativeVlan))
                        sw->setNativeVlan(*iface, nativeVlan);
                    sw->setAllowedVlans(*iface, allowed);
                    sw->setTrunk(*iface, trunk);
                }
            }
            if (iface->parent && dot1q > 0 && router && !router->setEncapsulation(*iface, dot1q, dot1qNative))
                warn(QString("%1: VLAN %2 on %3 could not be applied").arg(dev.hostname).arg(dot1q).arg(block.name));
            if (!addressLine.isEmpty()) {
                const QStringList parts = addressLine.split(' ', Qt::SkipEmptyParts);
                const auto address = parts.size() >= 2 ? Ipv4Address::parse(parts[0]) : std::nullopt;
                const auto mask = parts.size() >= 2 ? Ipv4Address::parse(parts[1]) : std::nullopt;
                const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
                const Result set = router && address && prefix ? router->setInterfaceAddress(*iface, *address, *prefix)
                                                               : Result::fail("not applicable");
                if (!set) {
                    if (addressLine == "dhcp")
                        warn(QString("%1 %2 gets its address by DHCP, which only computers can do so far").arg(dev.hostname, block.name));
                    else
                        warn(QString("%1: address \"%2\" on %3 could not be applied").arg(dev.hostname, addressLine, block.name));
                }
            }
        }

        QString pool; // the "ip dhcp pool" block being read
        for (const QString &line : globals) {
            if (!line.startsWith(' '))
                pool.clear();
            if (router && line.startsWith("ip dhcp pool ")) {
                pool = router->dhcpServer().addPool(line.mid(13).trimmed()).name;
            } else if (router && !pool.isEmpty()) {
                const QStringList parts = line.trimmed().split(' ', Qt::SkipEmptyParts);
                const auto first = Ipv4Address::parse(parts.value(1));
                const auto mask = Ipv4Address::parse(parts.value(2));
                const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
                bool applied = true;
                if (parts.value(0) == "network")
                    applied = first && prefix && router->dhcpServer().setPoolNetwork(pool, Ipv4Network(*first, *prefix));
                else if (parts.value(0) == "default-router")
                    applied = first && router->dhcpServer().setPoolRouter(pool, *first);
                else if (parts.value(0) == "dns-server")
                    applied = first && router->dhcpServer().setPoolDns(pool, *first);
                // Anything else in a pool (lease time, domain name, ...) has no effect here.
                if (!applied)
                    warn(QString("%1: DHCP pool %2: \"%3\" could not be applied").arg(dev.hostname, pool, line.trimmed()));
            } else if (router && line.startsWith("ip dhcp excluded-address ")) {
                const QStringList parts = line.mid(25).split(' ', Qt::SkipEmptyParts);
                const auto low = Ipv4Address::parse(parts.value(0));
                const auto high = parts.size() > 1 ? Ipv4Address::parse(parts[1]) : low;
                if (!low || !high || !router->dhcpServer().addExcluded(*low, *high))
                    warn(QString("%1: \"%2\" could not be applied").arg(dev.hostname, line.trimmed()));
            } else if (line.startsWith("ip route ") && layer3) {
                const QStringList parts = line.mid(9).split(' ', Qt::SkipEmptyParts);
                const auto network = parts.size() >= 3 ? Ipv4Address::parse(parts[0]) : std::nullopt;
                const auto mask = parts.size() >= 3 ? Ipv4Address::parse(parts[1]) : std::nullopt;
                const auto nextHop = parts.size() >= 3 ? Ipv4Address::parse(parts[2]) : std::nullopt;
                const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
                if (!router || !network || !prefix || !nextHop
                    || !router->addStaticRoute(Ipv4Network(*network, *prefix), *nextHop))
                    warn(QString("%1: route \"%2\" could not be imported (only routes via a next-hop address are supported)")
                             .arg(dev.hostname, line.trimmed()));
            } else if (line.startsWith("ip default-gateway ") && router && !layer3) {
                // A layer 2 switch's way out: a default route for its own traffic.
                const auto gateway = Ipv4Address::parse(line.mid(19).trimmed());
                if (!gateway || !router->addStaticRoute(Ipv4Network(Ipv4Address(), 0), *gateway))
                    warn(QString("%1: default gateway \"%2\" could not be applied").arg(dev.hostname, line.mid(19).trimmed()));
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
