#include "core/pktimport.h"

#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/pktfile.h"
#include "core/pktports.h"
#include "core/placeholder.h"
#include "core/switch.h"
#include "core/ptxml.h"

#include <QHash>
#include <QSet>
#include <algorithm>
#include <memory>

namespace sim {

namespace {

using ptxml::Element;

// The cables NetSim simulates, by Packet Tracer's medium (LINK/TYPE).
bool simulatedMedium(const QString &medium)
{
    return medium == "eCopper" || medium == "eFiber" || medium == "eSerial";
}

// A device's configuration lines NetSim keeps but does not apply, in file order. Separators
// ("!") are collapsed; an indented line whose parent line NetSim applied ("ip dhcp pool X")
// is preceded by a copy of that parent so it still reads in context.
QStringList keptLines(const QStringList &lines, const std::vector<bool> &keep, const std::vector<int> &parent)
{
    QStringList kept;
    int parentShown = -1;
    for (int i = 0; i < int(lines.size()); ++i) {
        if (!keep[size_t(i)])
            continue;
        const QString &line = lines[i];
        if (line == "!") {
            if (!kept.isEmpty() && kept.last() != "!")
                kept << line;
            continue;
        }
        const int up = parent[size_t(i)];
        if (line.startsWith(' ') && up >= 0 && !keep[size_t(up)] && parentShown != up) {
            kept << lines[up];
            parentShown = up;
        }
        kept << line;
    }
    return kept;
}

// ---- import ----
struct Importer {
    Importer(Topology &topology, int major) : t(topology), majorVersion(major) {}

    Topology &t;
    int majorVersion = 0;
    QStringList warnings;
    QSet<QString> warned;
    QHash<QString, Device *> byReference; // SAVE_REF_ID -> device
    // Devices whose modules and ports were taken from the file's module tree: no module is
    // fitted behind the file's back for them.
    QSet<const Device *> laidOut;
    QHash<int, QString> deviceRef;
    QHash<int, PtLinkKey> linkKey;

    void warn(const QString &message)
    {
        if (!warned.contains(message)) {
            warned.insert(message);
            warnings << message;
        }
    }

    // The port. For a device whose module tree the file did not give, a module that provides
    // the port is fitted (files and fixtures without a tree, older versions).
    Interface *port(Device &dev, const QString &name)
    {
        if (Interface *iface = dev.interface(name))
            return iface;
        if (laidOut.contains(&dev))
            return nullptr;
        const DeviceModel &model = dev.model();
        for (int slot = 0; slot < model.slotCount(); ++slot) {
            if (!dev.moduleInSlot(slot).isEmpty())
                continue;
            const QString label = model.moduleSlots[size_t(slot)].label;
            for (const ModuleSpec *module : modulesFor(model, slot)) {
                for (const PortSpec &spec : module->ports) {
                    if (spec.name.arg(label).compare(name, Qt::CaseInsensitive) == 0 && t.setModule(dev, slot, module->id))
                        return dev.interface(name);
                }
            }
        }
        return nullptr;
    }

    // Interface names a device must have: from its configuration and from the cables.
    static QStringList configuredInterfaces(const Element &engine)
    {
        QStringList names;
        if (const Element *config = engine.child(u"RUNNINGCONFIG")) {
            for (const Element *line : config->all(u"LINE")) {
                if (line->text.startsWith("interface "))
                    names << line->text.mid(10).trimmed();
            }
        }
        return names;
    }

    // Files before version 9 import as they always did: a model NetSim lacks becomes one of
    // NetSim's models of the same family that has the ports in use.
    static const DeviceModel *standIn(const QString &type, const QStringList &neededPorts)
    {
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

    void importDevice(Element &device, const QHash<QString, QStringList> &cabledPorts)
    {
        Element *engine = device.child(u"ENGINE");
        if (!engine)
            return;
        const Element *typeNode = engine->child(u"TYPE");
        const QString type = typeNode ? typeNode->text.trimmed() : QString();
        const QString modelName = typeNode ? typeNode->attribute(u"model") : QString();
        const QString name = engine->textOf(u"NAME");
        const QString reference = engine->textOf(u"SAVE_REF_ID");
        if (type == "Power Distribution Device")
            return; // rack furniture Packet Tracer adds by itself; it stays in the document

        double x = 0, y = 0;
        if (const Element *workspace = device.child(u"WORKSPACE")) {
            if (const Element *logical = workspace->child(u"LOGICAL")) {
                x = logical->textOf(u"X").toDouble() * kPositionScale;
                y = logical->textOf(u"Y").toDouble() * kPositionScale;
            }
        }
        const std::vector<PtPortRef> ports = ptPortNames(*engine);

        // Its own model if NetSim has it, else (from version 9 on) a placeholder.
        const DeviceModel *exact = findModel(modelName);
        if (exact && exact->ptType.compare(type, Qt::CaseInsensitive) != 0)
            exact = nullptr;
        // A computer is its network card: one NetSim cannot simulate makes it a placeholder.
        QString what = modelName.isEmpty() ? type : modelName;
        bool cardMissing = false;
        if (exact && exact->kind == DeviceKind::Pc && exact->slotCount() > 0 && engine->child(u"MODULE")) {
            const std::vector<QString> fitted = ptFittedModules(*engine);
            const ModuleSpec *card = fitted.empty() || fitted[0].isEmpty() ? nullptr : findModule(fitted[0]);
            if (int(fitted.size()) == exact->slotCount() && !(card && moduleFits(*exact, 0, *card))) {
                cardMissing = true;
                what = fitted[0].isEmpty() ? QString("%1 without a network card").arg(modelName)
                                           : QString("%1 with a %2 card").arg(modelName, fitted[0]);
                exact = nullptr;
            }
        }
        const DeviceModel *model = exact;
        if (!model && majorVersion < 9 && !cardMissing) {
            model = standIn(type, configuredInterfaces(*engine) + cabledPorts.value(reference));
            if (model && !modelName.isEmpty() && model->kind != DeviceKind::Pc)
                warn(QString("%1 is a %2, which is not in the catalog; imported as %3").arg(name, modelName, model->displayName));
        }

        Device *dev = nullptr;
        if (!model) {
            dev = importPlaceholder(*engine, type, modelName, name, ports, what);
        } else {
            dev = t.addDevice(*model, 0, 0);
            dev->name = name.isEmpty() ? model->hostnamePrefix : name.left(64);
            dev->hostname = dev->name;
            if (model == exact && engine->child(u"MODULE"))
                layOut(*dev, *engine, ports);
            if (dev->kind() == DeviceKind::Pc)
                importHost(*static_cast<Pc *>(dev), *engine, ports);
            else if (engine->child(u"RUNNINGCONFIG"))
                importConfig(*dev, *engine->child(u"RUNNINGCONFIG"), engine->child(u"VLANS"));
            importWireless(*dev, *engine);
        }
        dev->x = x;
        dev->y = y;
        if (!reference.isEmpty())
            byReference.insert(reference, dev);
        deviceRef.insert(dev->id(), reference);
    }

    // Modules as the file has them. A module NetSim cannot simulate in this model leaves its
    // slot empty in NetSim; its named ports are kept as ports NetSim does not simulate.
    void layOut(Device &dev, const Element &engine, const std::vector<PtPortRef> &ports)
    {
        const DeviceModel &model = dev.model();
        const std::vector<QString> fitted = ptFittedModules(engine);
        if (int(fitted.size()) != model.slotCount())
            return; // a tree NetSim cannot read: keep the defaults and fit modules as ports are used
        laidOut.insert(&dev);
        for (int slot = 0; slot < model.slotCount(); ++slot) {
            const QString &id = fitted[size_t(slot)];
            if (dev.moduleInSlot(slot).compare(id, Qt::CaseInsensitive) == 0)
                continue;
            const ModuleSpec *spec = id.isEmpty() ? nullptr : findModule(id);
            const bool usable = id.isEmpty() ? dev.slotMayBeEmpty(slot) : spec && moduleFits(model, slot, *spec);
            if (usable && t.setModule(dev, slot, spec ? spec->id : QString()))
                continue;
            if (id.isEmpty())
                continue; // a slot NetSim cannot leave empty keeps its card
            if (dev.slotMayBeEmpty(slot) && t.setModule(dev, slot, QString()))
                dev.unsimulatedModules.insert(slot, id); // the slot is occupied all the same
            warn(QString("%1 has a %2 module, which NetSim keeps but does not simulate yet").arg(dev.name, id));
        }
        for (const PtPortRef &ref : ports) {
            if (!ref.name.isEmpty() && !dev.interface(ref.name))
                dev.addOtherPort(ref.name, ref.ptType, ref.slotIndex);
        }
    }

    // A device NetSim does not simulate: its type, model, the named ports of its tree and
    // (on demand, when its cables are read) the ports its cables use.
    Device *importPlaceholder(const Element &engine, const QString &type, const QString &modelName, const QString &name,
                              const std::vector<PtPortRef> &ports, const QString &what)
    {
        PlaceholderDevice *dev = t.addPlaceholder(type, modelName);
        if (!name.isEmpty())
            dev->name = name.left(64);
        dev->hostname = dev->name;
        for (const PtPortRef &ref : ports) {
            if (!ref.name.isEmpty() && !dev->interface(ref.name))
                dev->addPort(ref.name, ref.ptType);
        }
        if (const Element *config = engine.child(u"RUNNINGCONFIG")) {
            QStringList lines;
            for (const Element *line : config->all(u"LINE"))
                lines << line->text;
            std::vector<bool> keep(size_t(lines.size()), true);
            for (int i = 0; i < int(lines.size()); ++i) {
                const QString &line = lines[i];
                if (line.startsWith("hostname ") && !line.mid(9).trimmed().isEmpty()) {
                    dev->hostname = line.mid(9).trimmed();
                    keep[size_t(i)] = false;
                } else if (line == "end") {
                    keep[size_t(i)] = false;
                }
            }
            dev->extraConfig = keptLines(lines, keep, std::vector<int>(size_t(lines.size()), -1));
        }
        warn(QString("%1 is a %2, which NetSim keeps but does not simulate yet").arg(dev->name, what));
        return dev;
    }

    void importHost(Pc &pc, const Element &engine, const std::vector<PtPortRef> &ports)
    {
        // The network card's PORT (a computer may list another port first). Only a tree whose
        // ports have no names at all (files NetSim cannot lay out) falls back to the first PORT.
        const Element *portNode = nullptr;
        bool named = false;
        for (const PtPortRef &ref : ports) {
            named = named || !ref.name.isEmpty();
            if (!portNode && ref.name.compare(pc.nic().name, Qt::CaseInsensitive) == 0)
                portNode = ref.port;
        }
        if (!portNode && !named) {
            const Element *module = engine.child(u"MODULE");
            portNode = module ? module->find(u"PORT") : nullptr;
        }
        if (!portNode)
            return;
        if (portNode->textOf(u"PORT_DHCP_ENABLE") == "true") {
            pc.setDhcpEnabled(true); // asks for its address once it is cabled
            return;
        }
        pc.setDhcpEnabled(false); // the file's state, not a fresh wireless card's DHCP
        const QString ipText = portNode->textOf(u"IP");
        if (!ipText.isEmpty()) {
            const auto address = Ipv4Address::parse(ipText);
            const auto mask = Ipv4Address::parse(portNode->textOf(u"SUBNET"));
            const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
            if (!address || !prefix || !pc.setAddress(*address, *prefix))
                warn(QString("%1: address %2 %3 could not be applied").arg(pc.name, ipText, portNode->textOf(u"SUBNET")));
        }
        QString gateway = engine.textOf(u"GATEWAY");
        if (gateway.isEmpty())
            gateway = portNode->textOf(u"PORT_GATEWAY");
        if (!gateway.isEmpty() && gateway != "0.0.0.0") {
            const auto address = Ipv4Address::parse(gateway);
            if (!address || !pc.setGateway(*address))
                warn(QString("%1: gateway %2 could not be applied").arg(pc.name, gateway));
        }
    }

    // Wireless settings, as Packet Tracer 9 saves them (decoded samples): an access point's are
    // ENGINE/WIRELESS_SERVER, a computer's card's ENGINE/WIRELESS_CLIENT, both holding a
    // WIRELESS_COMMON with SSID, AUTHEN_TYPE, ENCRYPT_TYPE and, for a key, WEP_PROCESS/KEY.
    // (The radio PORT of an access point holds none of them.) AUTHEN_TYPE 0 is an open network;
    // AUTHEN_TYPE 4 with ENCRYPT_TYPE 4 (AES) is WPA2-PSK; others are WEP (1), WPA-PSK (2),
    // WPA (3, 5 enterprise) and TKIP variants, which NetSim cannot represent: the SSID is
    // imported, the security stays the file's (the writer leaves it alone).
    void importWireless(Device &dev, const Element &engine)
    {
        QString *ssid = nullptr, *key = nullptr;
        QStringView section;
        if (dev.kind() == DeviceKind::AccessPoint) {
            auto &ap = static_cast<AccessPoint &>(dev);
            ssid = &ap.ssid;
            key = &ap.wirelessKey;
            section = u"WIRELESS_SERVER";
        } else if (dev.kind() == DeviceKind::Pc && !dev.interfaces().empty() && dev.interfaces().front()->media == PortMedia::Wireless) {
            ssid = &dev.interfaces().front()->ssid;
            key = &dev.interfaces().front()->wirelessKey;
            section = u"WIRELESS_CLIENT";
        } else {
            return;
        }
        const Element *wireless = engine.child(section);
        const Element *common = wireless ? wireless->child(u"WIRELESS_COMMON") : nullptr;
        if (!common)
            return;
        *ssid = common->textOf(u"SSID"); // the file's, even none, in place of a fresh card's "Default"
        const QString auth = common->textOf(u"AUTHEN_TYPE"), encrypt = common->textOf(u"ENCRYPT_TYPE");
        const Element *keyNode = common->find(u"KEY");
        const QString passphrase = keyNode ? keyNode->text : QString();
        if (auth == "0" || auth.isEmpty()) {
            key->clear();
        } else if (auth == "4" && encrypt == "4" && !passphrase.isEmpty()) {
            *key = passphrase;
        } else {
            key->clear();
            warn(QString("%1: its wireless security (authentication type %2) is not supported by NetSim; only the network name is "
                         "imported and the security is not saved")
                     .arg(dev.name, auth));
        }
    }

    // Features NetSim keeps but does not simulate are named once per device.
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
                warn(QString("%1 uses %2, which NetSim keeps but does not simulate yet").arg(dev.name, feature));
                return;
            }
        }
    }

    // "10,20,30-35" -> set; "all" -> empty (all VLANs); anything else ("add 10", "none") -> nullopt.
    static std::optional<QSet<int>> parseVlanList(const QString &text)
    {
        QSet<int> vlans;
        if (text.compare("all", Qt::CaseInsensitive) == 0)
            return vlans;
        for (const QString &part : text.split(',', Qt::SkipEmptyParts)) {
            bool okFirst = false, okLast = true;
            const int first = part.section('-', 0, 0).toInt(&okFirst);
            const int last = part.contains('-') ? part.section('-', 1, 1).toInt(&okLast) : first;
            if (!okFirst || !okLast || first < 1 || last > 4094 || last < first)
                return std::nullopt;
            for (int v = first; v <= last; ++v)
                vlans.insert(v);
        }
        if (vlans.isEmpty())
            return std::nullopt;
        return vlans;
    }

    // Configuration lines NetSim understands are applied; every other line is kept, on its
    // interface or on the device, in file order.
    void importConfig(Device &dev, const Element &config, const Element *vlanDatabase)
    {
        Router *router = dynamic_cast<Router *>(&dev);          // routers and switches
        auto *sw = dynamic_cast<MultilayerSwitch *>(&dev);      // layer 2 and layer 3 switches
        const bool layer3 = dev.kind() == DeviceKind::Router || (sw && sw->isLayer3());

        // VLAN database (kept outside the running-config on real switches).
        if (sw && vlanDatabase) {
            for (const Element *vlan : vlanDatabase->all(u"VLAN")) {
                const int number = vlan->attribute(u"number").toInt();
                if (number >= 2 && number <= 1001) // 1002-1005 are legacy defaults nobody uses
                    sw->createVlan(number, vlan->attribute(u"name"));
            }
        }

        QStringList lines;
        for (const Element *lineNode : config.all(u"LINE"))
            lines << lineNode->text;
        std::vector<bool> keep(size_t(lines.size()), false); // device-level lines kept, not applied
        std::vector<int> parent(size_t(lines.size()), -1);   // an indented global line's parent line

        struct Block {
            QString name;
            int start = 0; // the "interface" line
            QList<int> lines;
        };
        std::vector<Block> blocks;
        QList<int> globals;
        int current = -1;    // block being read
        int vlanBlock = 0;   // "vlan" block being read
        int lastGlobal = -1; // last unindented global line
        for (int i = 0; i < int(lines.size()); ++i) {
            const QString &line = lines[i];
            if (line.startsWith("interface ")) {
                blocks.push_back({line.mid(10).trimmed(), i, {}});
                current = int(blocks.size()) - 1;
                vlanBlock = 0;
                continue;
            }
            if (current >= 0 && line.startsWith(' ')) {
                blocks[size_t(current)].lines << i;
                continue;
            }
            current = -1;
            if (line.startsWith(' '))
                parent[size_t(i)] = lastGlobal;
            else
                lastGlobal = i;
            if (line.startsWith("hostname ") && !line.mid(9).trimmed().isEmpty()) {
                vlanBlock = 0;
                dev.hostname = line.mid(9).trimmed();
            } else if (sw && line.startsWith("vlan ") && line.mid(5).trimmed().toInt() > 0) {
                vlanBlock = line.mid(5).trimmed().toInt();
                sw->createVlan(vlanBlock);
            } else if (sw && vlanBlock > 0 && line.startsWith(" name ")) {
                sw->createVlan(vlanBlock, line.mid(6).trimmed());
            } else {
                if (!line.startsWith(' '))
                    vlanBlock = 0;
                globals << i;
            }
        }

        if (sw && sw->isLayer3()) {
            sw->setIpRouting(lines.contains("ip routing"));
            sw->noIpRoutingLine = !sw->ipRouting && lines.contains("no ip routing");
        }

        for (const Block &block : blocks) {
            const auto keepBlock = [&] {
                keep[size_t(block.start)] = true;
                for (int i : block.lines)
                    keep[size_t(i)] = true;
            };
            // The interface, creating virtual ones (and fitting modules) as needed.
            Interface *iface = nullptr;
            if (block.name.startsWith("Vlan", Qt::CaseInsensitive)) {
                // On a switch every VLAN interface is one of NetSim's, shut down or not as the
                // file says. A router's (an EtherSwitch card's, which NetSim does not simulate)
                // is kept as text.
                if (!sw) {
                    keepBlock();
                    continue;
                }
                bool numbered = false;
                const int vlan = block.name.mid(4).toInt(&numbered);
                if (numbered)
                    sw->createVlanInterface(vlan, &iface);
            } else if (block.name.contains('.')) {
                Interface *base = port(dev, block.name.section('.', 0, 0));
                if (base && base->media == PortMedia::Other) {
                    keepBlock(); // on a module NetSim does not simulate (reported already)
                    continue;
                }
                if (base && router)
                    router->addSubinterface(*base, block.name.section('.', 1, 1).toInt(), &iface);
            } else {
                iface = port(dev, block.name);
            }
            if (!iface) {
                warn(QString("%1: interface %2 does not exist on a %3; its configuration is kept but not simulated")
                         .arg(dev.name, block.name, dev.model().displayName));
                keepBlock();
                continue;
            }
            if (iface->media == PortMedia::Other) {
                for (int i : block.lines)
                    iface->extraConfig << lines[i];
                continue;
            }

            // Packet Tracer lists "shutdown" for disabled interfaces; no line means enabled.
            bool shutdown = false, trunk = false;
            int addressLine = -1, helperLine = -1, dot1qLine = -1;
            QString description;
            quint32 clockRate = 0;
            int dot1q = 0;
            bool dot1qNative = false;
            // Switchport lines: applied only on a switchport, each where its value is valid.
            int routedLine = -1, switchportLine = -1, accessLine = -1, nativeLine = -1, allowedLine = -1, encapsulationLine = -1;
            int modeLine = -1;
            QList<int> extra; // lines kept on the interface
            for (int index : block.lines) {
                const QString &line = lines[index];
                const QString l = line.trimmed();
                const QString lower = l.toLower();
                if (l == "shutdown")
                    shutdown = true;
                else if (l == "no switchport")
                    routedLine = index;
                else if (lower == "switchport")
                    switchportLine = index;
                else if (l.startsWith("ip address ") && !lower.endsWith(" secondary"))
                    addressLine = index;
                else if (l.startsWith("description "))
                    description = l.mid(12);
                else if (l.startsWith("clock rate "))
                    clockRate = l.mid(11).toUInt();
                else if (lower.startsWith("ip helper-address "))
                    helperLine = index;
                else if (lower.startsWith("switchport access vlan "))
                    accessLine = index;
                else if (lower == "switchport mode trunk" || lower == "switchport mode access") {
                    trunk = lower.endsWith("trunk");
                    modeLine = index;
                } else if (lower.startsWith("switchport trunk native vlan "))
                    nativeLine = index;
                else if (lower.startsWith("switchport trunk allowed vlan "))
                    allowedLine = index;
                else if (lower == "switchport trunk encapsulation dot1q")
                    encapsulationLine = index;
                else if (lower.startsWith("encapsulation dot1q ")) {
                    const QStringList parts = l.mid(20).split(' ', Qt::SkipEmptyParts);
                    dot1q = parts.value(0).toInt();
                    dot1qNative = parts.value(1).toLower() == "native";
                    dot1qLine = index;
                } else if (lower == "no ip address") {
                    // the default: NetSim's running configuration says so by itself
                } else if (lower == "no shutdown") {
                    iface->noShutdownLine = true; // the default, owned where the file has it
                } else {
                    extra << index;
                    noteUnsupported(dev, line);
                }
            }
            iface->adminUp = !shutdown;
            iface->description = description;
            iface->clockRate = clockRate;
            if (helperLine >= 0) {
                const QString helper = lines[helperLine].trimmed().mid(18).trimmed();
                const auto server = Ipv4Address::parse(helper);
                if (router && server && !iface->switchport) {
                    router->setHelperAddress(*iface, *server);
                } else {
                    warn(QString("%1: DHCP relay \"%2\" on %3 could not be applied").arg(dev.name, helper, block.name));
                    extra << helperLine;
                }
            }
            // Switchport lines; those that do not apply here (not a switch, a routed port, an
            // invalid VLAN, "allowed vlan add ...") are kept.
            const bool physicalSwitchPort = sw && !iface->isVirtual();
            if (routedLine >= 0 && !(physicalSwitchPort && sw->setSwitchport(*iface, false)))
                extra << routedLine;
            if (switchportLine >= 0 && !(physicalSwitchPort && sw->isLayer3() && iface->switchport))
                extra << switchportLine;
            const bool layer2 = physicalSwitchPort && iface->switchport;
            const auto vlanOf = [&](int line, int at) {
                bool ok = false;
                const int vlan = lines[line].trimmed().mid(at).trimmed().toInt(&ok);
                return ok && MultilayerSwitch::validVlanId(vlan) ? vlan : 0;
            };
            if (accessLine >= 0 && !(layer2 && vlanOf(accessLine, 23) > 0 && sw->setAccessVlan(*iface, vlanOf(accessLine, 23))))
                extra << accessLine;
            if (nativeLine >= 0 && !(layer2 && vlanOf(nativeLine, 29) > 0 && sw->setNativeVlan(*iface, vlanOf(nativeLine, 29))))
                extra << nativeLine;
            const auto allowed = allowedLine >= 0 ? parseVlanList(lines[allowedLine].trimmed().mid(30).trimmed()) : std::nullopt;
            if (layer2 && allowed)
                sw->setAllowedVlans(*iface, *allowed);
            else if (allowedLine >= 0)
                extra << allowedLine;
            if (layer2 && encapsulationLine >= 0)
                iface->trunkEncapsulation = true;
            else if (encapsulationLine >= 0)
                extra << encapsulationLine;
            if (layer2) {
                sw->setTrunk(*iface, trunk);
                iface->modeExplicit = modeLine >= 0;
            } else if (modeLine >= 0) {
                extra << modeLine;
            }
            if (dot1qLine >= 0 && !(iface->parent && dot1q > 0 && router && router->setEncapsulation(*iface, dot1q, dot1qNative))) {
                warn(QString("%1: VLAN %2 on %3 could not be applied").arg(dev.name).arg(dot1q).arg(block.name));
                extra << dot1qLine;
            }
            if (addressLine >= 0) {
                const QString address = lines[addressLine].trimmed().mid(11);
                const QStringList parts = address.split(' ', Qt::SkipEmptyParts);
                const auto host = parts.size() >= 2 ? Ipv4Address::parse(parts[0]) : std::nullopt;
                const auto mask = parts.size() >= 2 ? Ipv4Address::parse(parts[1]) : std::nullopt;
                const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
                const Result set = router && host && prefix ? router->setInterfaceAddress(*iface, *host, *prefix)
                                                            : Result::fail("not applicable");
                if (!set) {
                    if (address == "dhcp")
                        warn(QString("%1 %2 gets its address by DHCP, which only computers can do so far").arg(dev.name, block.name));
                    else
                        warn(QString("%1: address \"%2\" on %3 could not be applied").arg(dev.name, address, block.name));
                    extra << addressLine;
                }
            }
            std::sort(extra.begin(), extra.end());
            for (int i : extra)
                iface->extraConfig << lines[i];
        }

        QString pool; // the "ip dhcp pool" block being read
        for (int index : globals) {
            const QString &line = lines[index];
            bool applied = true;
            if (!line.startsWith(' '))
                pool.clear();
            if (line == "!") {
                applied = false; // a separator: kept where it helps reading the kept lines
            } else if (line == "end") {
                // NetSim's running configuration ends by itself
            } else if (router && line.startsWith("ip dhcp pool ")) {
                pool = router->dhcpServer().addPool(line.mid(13).trimmed()).name;
            } else if (router && !pool.isEmpty()) {
                const QStringList parts = line.trimmed().split(' ', Qt::SkipEmptyParts);
                const QString keyword = parts.value(0);
                const auto first = Ipv4Address::parse(parts.value(1));
                const auto mask = Ipv4Address::parse(parts.value(2));
                const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
                // Only what NetSim represents exactly: a network and mask, one router, one DNS
                // server. "default-router A B" is kept as it is, not cut to its first address.
                const bool oneAddress = keyword == "default-router" || keyword == "dns-server";
                if (oneAddress && parts.size() > 2 && first) {
                    applied = false;
                    warn(QString("%1: DHCP pool %2: \"%3\" is kept but not simulated (NetSim takes one address there)")
                             .arg(dev.name, pool, line.trimmed()));
                } else {
                    if (keyword == "network")
                        applied = parts.size() == 3 && first && prefix
                                  && router->dhcpServer().setPoolNetwork(pool, Ipv4Network(*first, *prefix));
                    else if (keyword == "default-router")
                        applied = parts.size() == 2 && first && router->dhcpServer().setPoolRouter(pool, *first);
                    else if (keyword == "dns-server")
                        applied = parts.size() == 2 && first && router->dhcpServer().setPoolDns(pool, *first);
                    else
                        applied = false; // lease time, domain name, ...: kept
                    if (!applied && QStringList({"network", "default-router", "dns-server"}).contains(keyword))
                        warn(QString("%1: DHCP pool %2: \"%3\" could not be applied").arg(dev.name, pool, line.trimmed()));
                }
            } else if (router && line.startsWith("ip dhcp excluded-address ")) {
                const QStringList parts = line.mid(25).split(' ', Qt::SkipEmptyParts);
                const auto low = Ipv4Address::parse(parts.value(0));
                const auto high = parts.size() > 1 ? Ipv4Address::parse(parts[1]) : low;
                applied = low && high && router->dhcpServer().addExcluded(*low, *high);
                if (!applied)
                    warn(QString("%1: \"%2\" could not be applied").arg(dev.name, line.trimmed()));
            } else if (line.startsWith("ip route ") && layer3) {
                const QStringList parts = line.mid(9).split(' ', Qt::SkipEmptyParts);
                const auto network = parts.size() >= 3 ? Ipv4Address::parse(parts[0]) : std::nullopt;
                const auto mask = parts.size() >= 3 ? Ipv4Address::parse(parts[1]) : std::nullopt;
                const auto nextHop = parts.size() >= 3 ? Ipv4Address::parse(parts[2]) : std::nullopt;
                const auto prefix = mask ? Ipv4Network::prefixFromMask(*mask) : std::nullopt;
                // Only "ip route <network> <mask> <next-hop>": a distance, "permanent", a name or a
                // tag would be lost (a floating route would become a primary one), so such a
                // route is kept as text.
                if (network && prefix && nextHop && parts.size() > 3) {
                    applied = false;
                    warn(QString("%1: route \"%2\" is kept but not simulated (NetSim's routes have no distance, name, tag or "
                                 "permanent flag)")
                             .arg(dev.name, line.trimmed()));
                } else {
                    applied = router && network && prefix && nextHop
                              && router->addStaticRoute(Ipv4Network(*network, *prefix), *nextHop);
                    if (!applied)
                        warn(QString("%1: route \"%2\" could not be imported (only routes via a next-hop address are supported)")
                                 .arg(dev.name, line.trimmed()));
                }
            } else if (line.startsWith("ip default-gateway ") && router && !layer3) {
                // A layer 2 switch's way out: a default route for its own traffic.
                const auto gateway = Ipv4Address::parse(line.mid(19).trimmed());
                applied = gateway && router->addStaticRoute(Ipv4Network(Ipv4Address(), 0), *gateway);
                if (!applied)
                    warn(QString("%1: default gateway \"%2\" could not be applied").arg(dev.name, line.mid(19).trimmed()));
            } else if (sw && sw->isLayer3() && (line == "ip routing" || line == "no ip routing")) {
                // applied above
            } else {
                applied = false;
                noteUnsupported(dev, line);
            }
            keep[size_t(index)] = !applied;
        }
        dev.extraConfig = keptLines(lines, keep, parent);
    }

    // The port a cable end names. One the device lacks (a console port, a port of a module
    // NetSim cannot name) is added as a port NetSim keeps but does not simulate.
    Interface *cableEnd(Device &dev, const QString &name, bool *added)
    {
        if (name.isEmpty())
            return nullptr;
        if (Interface *iface = dev.kind() == DeviceKind::Placeholder ? dev.interface(name) : port(dev, name))
            return iface;
        *added = *added || dev.kind() != DeviceKind::Placeholder;
        return &dev.addOtherPort(name, {});
    }

    void importLink(const Element &link)
    {
        const Element *cable = link.child(u"CABLE");
        if (!cable)
            return;
        const PtLinkKey key{cable->textOf(u"FROM"), {}, cable->textOf(u"TO"), {}};
        Device *from = byReference.value(key.fromRef);
        Device *to = byReference.value(key.toRef);
        const auto ports = cable->all(u"PORT");
        if (!from || !to || ports.size() != 2)
            return; // an end is not a device NetSim shows (furniture)
        const QString fromPort = ports[0]->text.trimmed(), toPort = ports[1]->text.trimmed();
        const QString medium = link.textOf(u"TYPE");
        const QString kind = cable->textOf(u"TYPE");
        const QString where = QString("%1 %2 and %3 %4").arg(from->name, fromPort, to->name, toPort);

        bool added = false;
        Interface *a = cableEnd(*from, fromPort, &added);
        Interface *b = cableEnd(*to, toPort, &added);
        if (!a || !b) {
            warn(QString("The cable between %1 was not imported: a port has no name").arg(where));
            return;
        }

        bool simulated = false;
        if (simulatedMedium(medium) && a->media != PortMedia::Other && b->media != PortMedia::Other) {
            std::optional<CableType> type;
            if (medium == "eCopper")
                type = kind == "eCrossOver" ? CableType::CopperCross : CableType::CopperStraight;
            else if (medium == "eFiber")
                type = CableType::Fiber;
            else
                type = CableType::Serial;
            // Our port may be of another medium than Packet Tracer's: fall back to whatever fits.
            simulated = t.connect(*a, *b, type) || t.connect(*a, *b);
        }
        if (!simulated) {
            if (a->media == PortMedia::Wireless || b->media == PortMedia::Wireless) {
                warn(QString("The cable between %1 was not imported: a wireless port takes no cable").arg(where));
                return;
            }
            if (const Result kept = t.connectPlaceholder(*a, *b, medium, kind); !kept) {
                warn(QString("The cable between %1 was not imported: %2").arg(where, kept.error));
                return;
            }
            // Cables between placeholders, and network cables to a placeholder or to a module
            // NetSim does not simulate, need no word of their own: their ends are reported.
            const bool placeholders = from->kind() == DeviceKind::Placeholder && to->kind() == DeviceKind::Placeholder;
            const bool simulatedEnds = a->media != PortMedia::Other && b->media != PortMedia::Other;
            if (!placeholders && (!simulatedMedium(medium) || added || simulatedEnds))
                warn(QString("The %1 cable between %2 is kept but not simulated yet").arg(medium.mid(1).toLower(), where));
        }
        linkKey.insert(a->link->id, {key.fromRef, fromPort, key.toRef, toPort});
    }

    Result run(Element &document)
    {
        Element *network = document.name == u"PACKETTRACER5" ? document.child(u"NETWORK") : nullptr;
        Element *devices = network ? network->child(u"DEVICES") : nullptr;
        if (!devices)
            return Result::fail("The file does not contain a Packet Tracer network");

        // Ports that cables plug into, per device, so older files' unknown models can be matched.
        QHash<QString, QStringList> cabledPorts;
        const Element *links = network->child(u"LINKS");
        if (links) {
            for (const Element *link : links->all(u"LINK")) {
                const Element *cable = link->child(u"CABLE");
                const auto ports = cable ? cable->all(u"PORT") : std::vector<Element *>();
                if (ports.size() == 2) {
                    cabledPorts[cable->textOf(u"FROM")] << ports[0]->text.trimmed();
                    cabledPorts[cable->textOf(u"TO")] << ports[1]->text.trimmed();
                }
            }
        }
        for (Element *device : devices->all(u"DEVICE"))
            importDevice(*device, cabledPorts);
        if (links) {
            for (const Element *link : links->all(u"LINK"))
                importLink(*link);
        }

        int drawings = 0;
        for (const char *shapes : {"LINES", "RECTANGLES", "ELLIPSES", "POLYGONS"}) {
            if (const Element *group = document.child(QString::fromLatin1(shapes)))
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
    std::unique_ptr<Element> root = ptxml::parse(xml, &parseError);
    if (!root) {
        outcome.result = Result::fail("The Packet Tracer file is damaged: " + parseError);
        return outcome;
    }
    int majorVersion = 0;
    if (root->name == u"PACKETTRACER5") {
        outcome.packetTracerVersion = root->textOf(u"VERSION");
        majorVersion = outcome.packetTracerVersion.section('.', 0, 0).toInt();
    }
    {
        // Dry run, so that a file we cannot use leaves the open network alone.
        Topology scratch;
        Importer check(scratch, majorVersion);
        outcome.result = check.run(*root);
        if (!outcome.result)
            return outcome;
    }
    const auto notify = std::move(target.onChanged);
    target.onChanged = nullptr; // one notification for the whole import
    target.clear();
    Importer importer(target, majorVersion);
    outcome.result = importer.run(*root);
    outcome.warnings = importer.warnings;
    // What NetSim owns of each device as imported: saving writes only what differs from it.
    QHash<int, OwnedState> snapshot;
    for (const auto &dev : target.devices())
        snapshot.insert(dev->id(), ownedState(*dev));
    QHash<int, OwnedLink> linkSnapshot;
    for (auto it = importer.linkKey.cbegin(); it != importer.linkKey.cend(); ++it) {
        if (const Link *link = target.link(it.key())) {
            OwnedLink owned = ownedLink(*link);
            owned.key = it.value();
            linkSnapshot.insert(it.key(), owned);
        }
    }
    target.onChanged = notify;
    target.notifyChanged();

    auto document = std::make_unique<PktDocument>();
    document->root = std::move(root);
    document->majorVersion = majorVersion;
    document->deviceRef = importer.deviceRef;
    document->linkKey = importer.linkKey;
    document->snapshot = snapshot;
    document->linkSnapshot = linkSnapshot;
    outcome.document = std::move(document);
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

std::optional<OwnedState> snapshotPtDevice(Element &device, int majorVersion)
{
    Topology scratch;
    Importer importer(scratch, majorVersion);
    importer.importDevice(device, {});
    if (scratch.devices().empty() || scratch.devices().front()->kind() == DeviceKind::Placeholder)
        return std::nullopt;
    return ownedState(*scratch.devices().front());
}

} // namespace sim
