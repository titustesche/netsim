#include "core/serializer.h"

#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/placeholder.h"
#include "core/router.h"
#include "core/switch.h"

#include <QHash>
#include <QJsonArray>
#include <QMap>
#include <algorithm>

namespace sim {

static QString kindName(DeviceKind kind)
{
    switch (kind) {
    case DeviceKind::Pc: return "pc";
    case DeviceKind::Switch: return "switch";
    case DeviceKind::Router: return "router";
    case DeviceKind::Hub: return "hub";
    case DeviceKind::MultilayerSwitch: return "l3switch";
    case DeviceKind::AccessPoint: return "accesspoint";
    case DeviceKind::Placeholder: return "placeholder";
    }
    return {};
}

static std::optional<DeviceKind> kindFromName(const QString &name)
{
    if (name == "pc") return DeviceKind::Pc;
    if (name == "switch") return DeviceKind::Switch;
    if (name == "router") return DeviceKind::Router;
    if (name == "hub") return DeviceKind::Hub;
    if (name == "l3switch") return DeviceKind::MultilayerSwitch;
    if (name == "accesspoint") return DeviceKind::AccessPoint;
    if (name == "placeholder") return DeviceKind::Placeholder;
    return std::nullopt;
}

static QJsonObject dhcpToJson(const DhcpServer &server)
{
    QJsonArray pools;
    for (const DhcpPool &pool : server.pools()) {
        QJsonObject p{{"name", pool.name}};
        if (pool.hasNetwork) {
            p["network"] = pool.network.address().toString();
            p["prefix"] = pool.network.prefix();
        }
        if (!pool.defaultRouter.isNull())
            p["router"] = pool.defaultRouter.toString();
        if (!pool.dnsServer.isNull())
            p["dns"] = pool.dnsServer.toString();
        pools.append(p);
    }
    QJsonArray excluded;
    for (const DhcpServer::Range &range : server.excluded())
        excluded.append(QJsonObject{{"low", range.low.toString()}, {"high", range.high.toString()}});
    QJsonObject out;
    if (!pools.isEmpty())
        out["pools"] = pools;
    if (!excluded.isEmpty())
        out["excluded"] = excluded;
    return out;
}

static bool dhcpFromJson(const QJsonObject &json, DhcpServer &server)
{
    for (const QJsonValue &value : json["excluded"].toArray()) {
        const auto low = Ipv4Address::parse(value["low"].toString());
        const auto high = Ipv4Address::parse(value["high"].toString());
        if (!low || !high || !server.addExcluded(*low, *high))
            return false;
    }
    for (const QJsonValue &value : json["pools"].toArray()) {
        const QJsonObject p = value.toObject();
        const QString name = p["name"].toString();
        if (name.isEmpty())
            return false;
        server.addPool(name);
        if (p.contains("network")) {
            const auto network = Ipv4Address::parse(p["network"].toString());
            const int prefix = p["prefix"].toInt(-1);
            if (!network || prefix < 0 || prefix > 32 || !server.setPoolNetwork(name, Ipv4Network(*network, prefix)))
                return false;
        }
        for (const char *key : {"router", "dns"}) {
            if (!p.contains(key))
                continue;
            const auto address = Ipv4Address::parse(p[key].toString());
            if (!address)
                return false;
            if (key == QLatin1String("router"))
                server.setPoolRouter(name, *address);
            else
                server.setPoolDns(name, *address);
        }
    }
    return true;
}

static QJsonArray linesToJson(const QStringList &lines)
{
    QJsonArray out;
    for (const QString &line : lines)
        out.append(line);
    return out;
}

static QStringList linesFromJson(const QJsonValue &value)
{
    QStringList out;
    for (const QJsonValue &line : value.toArray())
        out << line.toString();
    return out;
}

QJsonObject toJson(const Topology &topology)
{
    QJsonArray devices;
    for (const auto &dev : topology.devices()) {
        QJsonObject d;
        d["id"] = dev->id();
        d["kind"] = kindName(dev->kind());
        if (const auto *placeholder = dynamic_cast<const PlaceholderDevice *>(dev.get())) {
            d["ptType"] = placeholder->ptType;
            d["ptModel"] = placeholder->ptModel;
        } else {
            d["model"] = dev->model().id;
        }
        // Slot index -> module; a slot emptied of its default module is written as "".
        QJsonArray modules;
        for (int slot = 0; slot < dev->model().slotCount(); ++slot) {
            if (!dev->moduleInSlot(slot).isEmpty() || !dev->model().defaultModules[size_t(slot)].isEmpty())
                modules.append(QJsonObject{{"slot", slot}, {"module", dev->moduleInSlot(slot)}});
        }
        if (!modules.isEmpty())
            d["modules"] = modules;
        // Slot index -> a Packet Tracer module NetSim keeps but does not simulate there.
        QJsonArray unsimulated;
        for (auto it = dev->unsimulatedModules.cbegin(); it != dev->unsimulatedModules.cend(); ++it)
            unsimulated.append(QJsonObject{{"slot", it.key()}, {"module", it.value()}});
        if (!unsimulated.isEmpty())
            d["unsimulatedModules"] = unsimulated;
        if (dev->kind() == DeviceKind::AccessPoint) {
            const auto *ap = static_cast<const AccessPoint *>(dev.get());
            d["ssid"] = ap->ssid;
            d["wirelessKey"] = ap->wirelessKey;
            d["range"] = ap->range;
            d["radioEnabled"] = ap->radioEnabled;
        }
        const bool multilayer = dev->kind() == DeviceKind::MultilayerSwitch;
        const auto *sw = dynamic_cast<const MultilayerSwitch *>(dev.get()); // layer 2 and layer 3 switches
        if (multilayer)
            d["ipRouting"] = sw->ipRouting;
        if (sw) {
            QJsonArray vlans;
            for (auto it = sw->vlans().begin(); it != sw->vlans().end(); ++it) {
                if (it.key() != 1)
                    vlans.append(QJsonObject{{"id", it.key()}, {"name", it.value()}});
            }
            if (!vlans.isEmpty())
                d["vlans"] = vlans;
        }
        d["name"] = dev->name;
        d["hostname"] = dev->hostname;
        d["x"] = dev->x;
        d["y"] = dev->y;
        QJsonArray interfaces;
        for (const auto &iface : dev->interfaces()) {
            if (iface->internal)
                continue; // an access point's radio ports carry no configuration of their own
            QJsonObject i;
            i["name"] = iface->name;
            i["adminUp"] = iface->adminUp;
            if (iface->media == PortMedia::Other) { // not one of the model's ports: made again when loading
                i["media"] = portMediaName(iface->media);
                i["ptType"] = iface->ptType;
                if (iface->slot >= 0) // a port of a module NetSim does not simulate
                    i["slot"] = iface->slot;
            }
            if (!iface->extraConfig.isEmpty())
                i["extraConfig"] = linesToJson(iface->extraConfig);
            if (!iface->description.isEmpty())
                i["description"] = iface->description;
            if (multilayer && !iface->isVirtual())
                i["switchport"] = iface->switchport;
            if (iface->parent) {
                i["parent"] = iface->parent->name;
                i["dot1q"] = iface->dot1q;
                if (iface->dot1qNative)
                    i["native"] = true;
            }
            if (iface->svi > 0)
                i["svi"] = iface->svi;
            if (iface->switchport) {
                // Only what differs from a default access port in VLAN 1.
                if (iface->mode == SwitchportMode::Trunk)
                    i["mode"] = "trunk";
                if (iface->modeExplicit)
                    i["modeExplicit"] = true;
                if (iface->trunkEncapsulation)
                    i["trunkEncapsulation"] = true;
                if (iface->accessVlan != 1)
                    i["accessVlan"] = iface->accessVlan;
                if (iface->nativeVlan != 1)
                    i["nativeVlan"] = iface->nativeVlan;
                if (!iface->allowedVlans.isEmpty()) {
                    QList<int> sorted(iface->allowedVlans.begin(), iface->allowedVlans.end());
                    std::sort(sorted.begin(), sorted.end());
                    QJsonArray allowed;
                    for (int v : sorted)
                        allowed.append(v);
                    i["allowedVlans"] = allowed;
                }
            }
            if (iface->clockRate != 0)
                i["clockRate"] = qint64(iface->clockRate);
            if (iface->media == PortMedia::Wireless) {
                i["ssid"] = iface->ssid;
                i["wirelessKey"] = iface->wirelessKey;
            }
            if (iface->hasHelper)
                i["helper"] = iface->helperAddress.toString();
            // An address obtained by DHCP is not configuration: the computer asks again after loading.
            const bool leased = dev->kind() == DeviceKind::Pc && static_cast<const Pc *>(dev.get())->dhcpEnabled();
            if (iface->hasAddress && !leased) {
                i["address"] = iface->address.toString();
                i["prefix"] = iface->prefix;
            }
            interfaces.append(i);
        }
        d["interfaces"] = interfaces;
        const DhcpServer *dhcp = nullptr;
        if (dev->kind() == DeviceKind::Pc) {
            const Pc *pc = static_cast<const Pc *>(dev.get());
            if (pc->dhcpEnabled())
                d["dhcpClient"] = true;
            else if (pc->hasGateway)
                d["gateway"] = pc->gateway.toString();
            dhcp = pc->dhcpServer();
        } else if (const Router *router = dynamic_cast<const Router *>(dev.get())) {
            dhcp = &router->dhcpServer();
            QJsonArray routes;
            for (const Route &route : router->staticRoutes()) {
                QJsonObject r;
                r["network"] = route.network.address().toString();
                r["prefix"] = route.network.prefix();
                r["nextHop"] = route.nextHop.toString();
                routes.append(r);
            }
            d["routes"] = routes;
        }
        if (dhcp) {
            const QJsonObject server = dhcpToJson(*dhcp);
            if (!server.isEmpty())
                d["dhcp"] = server;
        }
        if (!dev->extraConfig.isEmpty())
            d["extraConfig"] = linesToJson(dev->extraConfig);
        devices.append(d);
    }

    QJsonArray links;
    for (const auto &l : topology.links()) {
        if (l->type == CableType::Wireless)
            continue; // associations are re-established from SSIDs and positions
        const auto end = [](const Interface *iface) {
            QJsonObject e;
            e["device"] = iface->device->id();
            e["interface"] = iface->name;
            return e;
        };
        QJsonObject link;
        link["a"] = end(l->a);
        link["b"] = end(l->b);
        link["cable"] = cableTypeName(l->type);
        if (l->type == CableType::Placeholder) {
            link["ptMedium"] = l->ptMedium;
            link["ptCableType"] = l->ptCableType;
        }
        links.append(link);
    }

    QJsonObject root;
    root["version"] = kFileVersion;
    root["devices"] = devices;
    root["links"] = links;
    return root;
}

// ---- migration of version 1 and 2 files ----

namespace {

struct MigratedDevice {
    const DeviceModel *model = nullptr; // null: left alone, build() reports what is wrong
    QString name;                       // as the warnings call it
    QHash<QString, QString> rename;     // old port name -> new port name
    QHash<QString, PortMedia> ports;    // every port the migrated device has
};

QString defaultModelId(const QString &kind)
{
    if (kind == "pc") return "PC-PT";
    if (kind == "switch") return "2960-24TT";
    if (kind == "router") return "Router-Generic"; // the only router there was
    if (kind == "hub") return "Hub-PT";
    if (kind == "l3switch") return "3560-24PS";
    if (kind == "accesspoint") return "AccessPoint-PT";
    return {};
}

// The module that replaces one of NetSim's former modules; a null string means none does.
QString replacementModule(const QString &module, bool laptop)
{
    if (module == "NIC-FE")
        return laptop ? "PT-LAPTOP-NM-1CFE" : "PT-HOST-NM-1CFE";
    if (module == "NIC-WLAN")
        return laptop ? "PT-LAPTOP-NM-1W" : "PT-HOST-NM-1W";
    if (module == "HWIC-1FE")
        return "HWIC-1GE-SFP";
    if (module == "NIM-1GE-SFP")
        return QString();
    return module;
}

bool isEthernetPort(const PortSpec &port)
{
    return port.media == PortMedia::Copper
        && (port.name.startsWith("FastEthernet") || port.name.startsWith("GigabitEthernet")
            || port.name.startsWith("Ethernet"));
}

// Whether a saved port holds anything worth a warning when its port is gone.
bool hasSettings(const QJsonObject &i)
{
    for (const char *key : {"address", "helper", "parent", "mode", "accessVlan", "nativeVlan", "allowedVlans"}) {
        if (i.contains(key))
            return true;
    }
    return !i["description"].toString().isEmpty() || i["clockRate"].toInteger(0) != 0
        || !i["ssid"].toString().isEmpty() || !i["wirelessKey"].toString().isEmpty();
}

QString baseName(const QString &name) { return name.section('.', 0, 0); }

QString renamed(const MigratedDevice &dev, const QString &name)
{
    const QString base = baseName(name);
    return dev.rename.value(base, base) + name.mid(base.size());
}

// A port a Router-Generic or Hub-PT file used that only exists once a module is fitted.
struct Candidate {
    QString port;
    int slot = -1; // slot index that needs `module`, or -1 when the port is there anyway
    QString module;
};

// Copper Ethernet ports of a model in layout order: the ones it has by default, then the ones
// a module in an empty slot would add.
std::vector<Candidate> copperEthernetPorts(const DeviceModel &model)
{
    std::vector<Candidate> found;
    for (const PortSpec &port : model.ports) {
        if (isEthernetPort(port))
            found.push_back({port.name, -1, {}});
    }
    for (int slot = 0; slot < model.slotCount(); ++slot) {
        const QString &fitted = model.defaultModules[size_t(slot)];
        const ModuleSpec *module = fitted.isEmpty() ? nullptr : findModule(fitted);
        for (size_t n = 0; module && n < module->ports.size(); ++n) {
            if (isEthernetPort(module->ports[n]))
                found.push_back({module->ports[n].name.arg(model.moduleSlots[size_t(slot)].label), -1, {}});
        }
    }
    for (int slot = 0; slot < model.slotCount(); ++slot) {
        if (!model.defaultModules[size_t(slot)].isEmpty())
            continue;
        for (const ModuleSpec *module : modulesFor(model, slot)) {
            if (!module->ports.empty() && isEthernetPort(module->ports[0])) {
                found.push_back({module->ports[0].name.arg(model.moduleSlots[size_t(slot)].label), slot, module->id});
                break;
            }
        }
    }
    return found;
}

} // namespace

QJsonObject migrateToV3(const QJsonObject &old, QStringList *warnings)
{
    const int version = old["version"].toInt(-1);
    if ((version != 1 && version != 2) || !old["devices"].isArray() || !old["links"].isArray())
        return old;
    const auto warn = [warnings](const QString &text) {
        if (warnings)
            warnings->append(text);
    };

    const QJsonArray oldLinks = old["links"].toArray();
    const auto isCabled = [&](int device, const QString &port) {
        for (const QJsonValue &value : oldLinks) {
            for (const char *key : {"a", "b"}) {
                const QJsonObject end = value[key].toObject();
                if (end["device"].toInt(-1) == device && end["interface"].toString() == port)
                    return true;
            }
        }
        return false;
    };

    QHash<int, MigratedDevice> migrated;
    QJsonArray devices;
    for (const QJsonValue &value : old["devices"].toArray()) {
        QJsonObject d = value.toObject();
        const int id = d["id"].toInt(-1);
        if (!d.contains("name"))
            d["name"] = d["hostname"]; // one name served both purposes before version 3
        const QString oldId = d.contains("model") ? d["model"].toString() : defaultModelId(d["kind"].toString());
        const QString newId = oldId.compare("Router-Generic", Qt::CaseInsensitive) == 0 ? "Router-PT" : oldId;
        MigratedDevice dev;
        dev.model = findModel(newId);
        dev.name = d["hostname"].toString().isEmpty() ? QString("Device%1").arg(id) : d["hostname"].toString();
        if (!dev.model || id <= 0) {
            devices.append(d);
            continue;
        }
        const DeviceModel &model = *dev.model;
        d["model"] = model.id;

        const auto usedPort = [&](const QString &port) {
            if (isCabled(id, port))
                return true;
            for (const QJsonValue &i : d["interfaces"].toArray()) {
                if (i["name"].toString() == port && hasSettings(i.toObject()))
                    return true;
            }
            return false;
        };

        // Modules: slot numbers become slot indexes, former modules their replacements.
        // (ISR4331 numbered its two NIM slots 1 and 2; its indexes 0 and 1 are SFP slots.)
        const int slotShift = oldId.compare("ISR4331", Qt::CaseInsensitive) == 0 ? 1 : 0;
        const bool laptop = model.id == "Laptop-PT";
        QMap<int, QString> fitted; // slot index -> module ("" = emptied)
        for (const QJsonValue &moduleValue : d["modules"].toArray()) {
            const QJsonObject m = moduleValue.toObject();
            const int number = m["slot"].toInt(-1);
            const int index = number + slotShift;
            const QString module = m["module"].toString();
            const QString replacement = replacementModule(module, laptop);
            const ModuleSpec *spec = findModule(replacement);
            if (module.isEmpty() || (!replacement.isNull() && !spec)) {
                fitted[index] = module; // an empty slot, or an id build() will refuse
                continue;
            }
            if (replacement.isNull()) {
                warn(QString("%1: module %2 in slot %3 removed, Packet Tracer has no such module")
                         .arg(dev.name, module).arg(number));
                continue;
            }
            if (index < 0 || index >= model.slotCount() || !moduleFits(model, index, *spec)) {
                warn(QString("%1: module %2 in slot %3 removed, it does not fit %4")
                         .arg(dev.name, module).arg(number).arg(model.displayName));
                continue;
            }
            if (module == "HWIC-1FE") { // copper FastEthernet0/n/0 is now fibre GigabitEthernet0/n/0
                dev.rename[QString("FastEthernet0/%1/0").arg(number)] =
                    spec->ports[0].name.arg(model.moduleSlots[size_t(index)].label);
            }
            fitted[index] = replacement;
        }

        // Ports of the former generic router: its Gigabit ports become Router-PT's copper
        // Ethernet ports in order; one that needs a module gets it when it was used.
        if (oldId.compare("Router-Generic", Qt::CaseInsensitive) == 0) {
            const std::vector<Candidate> targets = copperEthernetPorts(model);
            for (size_t n = 0; n < targets.size() && n < 4; ++n) {
                const QString oldPort = QString("GigabitEthernet0/%1").arg(n);
                if (targets[n].slot >= 0 && !usedPort(oldPort))
                    continue;
                dev.rename[oldPort] = targets[n].port;
                if (targets[n].slot >= 0)
                    fitted[targets[n].slot] = targets[n].module;
            }
        }
        // Hub-PT has six ports now: FastEthernet6 and up need a repeater module.
        if (model.kind == DeviceKind::Hub) {
            for (int slot = 0; slot < model.slotCount(); ++slot) {
                const QString port = QString("FastEthernet%1").arg(model.moduleSlots[size_t(slot)].label);
                if (!model.defaultModules[size_t(slot)].isEmpty() || fitted.contains(slot) || !usedPort(port))
                    continue;
                for (const ModuleSpec *module : modulesFor(model, slot)) {
                    if (!module->ports.empty() && module->ports[0].name.arg(model.moduleSlots[size_t(slot)].label) == port)
                        fitted[slot] = module->id;
                }
            }
        }

        QJsonArray modules;
        for (auto it = fitted.begin(); it != fitted.end(); ++it)
            modules.append(QJsonObject{{"slot", it.key()}, {"module", it.value()}});
        if (modules.isEmpty())
            d.remove("modules");
        else
            d["modules"] = modules;

        // The ports the migrated device has.
        for (const PortSpec &port : model.ports)
            dev.ports[port.name] = port.media;
        for (int slot = 0; slot < model.slotCount(); ++slot) {
            const QString module = fitted.contains(slot) ? fitted[slot] : model.defaultModules[size_t(slot)];
            const ModuleSpec *spec = module.isEmpty() ? nullptr : findModule(module);
            for (size_t n = 0; spec && n < spec->ports.size(); ++n)
                dev.ports[spec->ports[n].name.arg(model.moduleSlots[size_t(slot)].label)] = spec->ports[n].media;
        }

        // Saved ports: renamed, or dropped when the port is gone.
        QJsonArray interfaces;
        for (const QJsonValue &ifaceValue : d["interfaces"].toArray()) {
            QJsonObject i = ifaceValue.toObject();
            const QString oldName = i["name"].toString();
            if (!i.contains("svi")) { // virtual VLAN interfaces are made from their description
                const QString name = renamed(dev, oldName);
                if (!dev.ports.contains(baseName(name))) {
                    if (hasSettings(i))
                        warn(QString("%1 %2: settings removed, the port does not exist on %3")
                                 .arg(dev.name, oldName, model.displayName));
                    continue;
                }
                i["name"] = name;
                if (i.contains("parent"))
                    i["parent"] = renamed(dev, i["parent"].toString());
            }
            interfaces.append(i);
        }
        d["interfaces"] = interfaces;
        migrated.insert(id, dev);
        devices.append(d);
    }

    // Cables: renamed, or dropped when a port is gone or is no longer the medium of the cable.
    QJsonArray links;
    for (const QJsonValue &value : oldLinks) {
        QJsonObject link = value.toObject();
        std::optional<PortMedia> media[2];
        bool keep = true;
        const char *keys[2] = {"a", "b"};
        for (int n = 0; n < 2 && keep; ++n) {
            QJsonObject end = link[keys[n]].toObject();
            const auto found = migrated.constFind(end["device"].toInt(-1));
            if (found == migrated.constEnd())
                continue; // unknown device (build() reports it) or one that is not migrated
            const QString oldPort = end["interface"].toString();
            const QString port = renamed(*found, oldPort);
            const auto portMedia = found->ports.constFind(port);
            if (portMedia == found->ports.constEnd()) {
                warn(QString("%1 %2: cable removed, the port does not exist on %3")
                         .arg(found->name, oldPort, found->model->displayName));
                keep = false;
                break;
            }
            media[n] = *portMedia;
            end["interface"] = port;
            link[keys[n]] = end;
        }
        if (keep) {
            const auto cable = link.contains("cable") ? cableTypeFromName(link["cable"].toString()) : std::nullopt;
            for (int n = 0; n < 2 && keep; ++n) {
                if (!media[n])
                    continue;
                const bool wrong = cable ? *media[n] != cableMedia(*cable) : (media[1 - n] && media[n] != media[1 - n]);
                if (wrong) {
                    const QJsonObject end = value[keys[n]].toObject();
                    warn(QString("%1 %2: cable removed, the port is now %3")
                             .arg(migrated[end["device"].toInt()].name, end["interface"].toString(), portMediaName(*media[n])));
                    keep = false;
                }
            }
        }
        if (keep)
            links.append(link);
    }

    QJsonObject result = old;
    result["version"] = 3;
    result["devices"] = devices;
    result["links"] = links;
    return result;
}

static Result build(const QJsonObject &json, Topology &t)
{
    if (!json.contains("version") || !json["devices"].isArray() || !json["links"].isArray())
        return Result::fail("Not a network file");
    const int version = json["version"].toInt(-1);
    if (version < 1 || version > kFileVersion)
        return Result::fail("Unsupported file version");

    for (const QJsonValue &value : json["devices"].toArray()) {
        const QJsonObject d = value.toObject();
        const auto kind = kindFromName(d["kind"].toString());
        const int id = d["id"].toInt(-1);
        if (!kind || id <= 0)
            return Result::fail("Not a network file");
        Device *dev = nullptr;
        if (*kind == DeviceKind::Placeholder) {
            dev = t.addPlaceholder(d["ptType"].toString(), d["ptModel"].toString(), id);
        } else {
            // Files from before device models existed only name the kind.
            const DeviceModel *model = d.contains("model") ? findModel(d["model"].toString()) : defaultModel(*kind);
            if (!model || model->kind != *kind)
                return Result::fail(QString("Unknown device model %1").arg(d["model"].toString()));
            dev = t.addDeviceWithId(*model, id);
        }
        if (!dev)
            return Result::fail(QString("Duplicate device id %1").arg(id));
        dev->extraConfig = linesFromJson(d["extraConfig"]);
        for (const QJsonValue &moduleValue : d["modules"].toArray()) {
            const QJsonObject m = moduleValue.toObject();
            const Result fitted = t.setModule(*dev, m["slot"].toInt(-1), m["module"].toString());
            if (!fitted)
                return fitted;
        }
        if (dev->kind() == DeviceKind::Pc)
            static_cast<Pc *>(dev)->setDhcpEnabled(false); // the file's state ("dhcpClient" below), not a fresh card's
        for (const QJsonValue &moduleValue : d["unsimulatedModules"].toArray()) {
            const QJsonObject m = moduleValue.toObject();
            const int slot = m["slot"].toInt(-1);
            if (slot >= 0 && slot < dev->model().slotCount() && dev->moduleInSlot(slot).isEmpty() && !m["module"].toString().isEmpty())
                dev->unsimulatedModules.insert(slot, m["module"].toString());
        }
        Router *router = dynamic_cast<Router *>(dev); // routers and multilayer switches
        auto *mls = dynamic_cast<MultilayerSwitch *>(dev);
        if (mls) {
            mls->ipRouting = mls->isLayer3() && d["ipRouting"].toBool(false);
            for (const QJsonValue &vlanValue : d["vlans"].toArray()) {
                const QJsonObject v = vlanValue.toObject();
                if (!mls->createVlan(v["id"].toInt(-1), v["name"].toString()))
                    return Result::fail(QString("Invalid VLAN in device %1").arg(dev->name));
            }
        }
        if (dev->kind() == DeviceKind::AccessPoint) {
            auto *ap = static_cast<AccessPoint *>(dev);
            ap->ssid = d["ssid"].toString("Default");
            ap->wirelessKey = d["wirelessKey"].toString();
            ap->range = qBound(20.0, d["range"].toDouble(250), 5000.0);
            ap->radioEnabled = d["radioEnabled"].toBool(true);
        }
        dev->hostname = d["hostname"].toString();
        if (dev->hostname.isEmpty())
            dev->hostname = QString("Device%1").arg(id);
        dev->name = d["name"].toString();
        if (dev->name.isEmpty())
            dev->name = dev->hostname;
        dev->x = d["x"].toDouble();
        dev->y = d["y"].toDouble();
        const Result badAddress = Result::fail(QString("Invalid address in device %1").arg(dev->name));

        for (const QJsonValue &ifaceValue : d["interfaces"].toArray()) {
            const QJsonObject i = ifaceValue.toObject();
            Interface *iface = dev->interface(i["name"].toString());
            // Ports NetSim does not simulate, and virtual interfaces, are created from their description.
            if (!iface && i["media"].toString() == portMediaName(PortMedia::Other) && !i.contains("parent")
                && !i.contains("svi") && !i["name"].toString().isEmpty()) {
                const int slot = i["slot"].toInt(-1); // the slot of a module NetSim does not simulate
                iface = &dev->addOtherPort(i["name"].toString(), i["ptType"].toString(),
                                           slot >= 0 && slot < dev->model().slotCount() ? slot : -1);
            }
            if (!iface && i.contains("svi") && mls)
                mls->createVlanInterface(i["svi"].toInt(-1), &iface);
            if (!iface && i.contains("parent") && router) {
                Interface *parent = dev->interface(i["parent"].toString());
                const int number = i["name"].toString().section('.', -1).toInt();
                if (parent && router->addSubinterface(*parent, number, &iface) && i["dot1q"].toInt(0) > 0
                    && !router->setEncapsulation(*iface, i["dot1q"].toInt(), i["native"].toBool(false)))
                    iface = nullptr;
            }
            if (!iface)
                return Result::fail(QString("Unknown interface %1 in device %2")
                                        .arg(i["name"].toString(), dev->name));
            iface->adminUp = i["adminUp"].toBool(iface->adminUp);
            iface->extraConfig = linesFromJson(i["extraConfig"]);
            iface->description = i["description"].toString();
            iface->clockRate = quint32(i["clockRate"].toInteger(0));
            iface->ssid = i["ssid"].toString();
            iface->wirelessKey = i["wirelessKey"].toString();
            if (dev->kind() == DeviceKind::MultilayerSwitch && !iface->isVirtual())
                iface->switchport = i["switchport"].toBool(true);
            if (iface->switchport) {
                iface->mode = i["mode"].toString() == "trunk" ? SwitchportMode::Trunk : SwitchportMode::Access;
                iface->modeExplicit = i["modeExplicit"].toBool(false);
                iface->trunkEncapsulation = i["trunkEncapsulation"].toBool(false);
                iface->accessVlan = i["accessVlan"].toInt(1);
                iface->nativeVlan = i["nativeVlan"].toInt(1);
                iface->allowedVlans.clear();
                for (const QJsonValue &allowed : i["allowedVlans"].toArray())
                    iface->allowedVlans.insert(allowed.toInt());
                if (!MultilayerSwitch::validVlanId(iface->accessVlan) || !MultilayerSwitch::validVlanId(iface->nativeVlan))
                    return Result::fail(QString("Invalid VLAN in device %1").arg(dev->name));
            }
            if (i.contains("helper")) {
                const auto helper = Ipv4Address::parse(i["helper"].toString());
                if (!helper || !router)
                    return badAddress;
                router->setHelperAddress(*iface, *helper);
            }
            if (!i.contains("address"))
                continue;
            const auto address = Ipv4Address::parse(i["address"].toString());
            const int prefix = i["prefix"].toInt(-1);
            if (!address)
                return badAddress;
            Result set = Result::fail({});
            if (dev->kind() == DeviceKind::Pc)
                set = static_cast<Pc *>(dev)->setAddress(*address, prefix);
            else if (router)
                set = router->setInterfaceAddress(*iface, *address, prefix);
            if (!set)
                return badAddress;
        }

        if (dev->kind() == DeviceKind::Pc && d.contains("gateway")) {
            const auto gateway = Ipv4Address::parse(d["gateway"].toString());
            if (!gateway || !static_cast<Pc *>(dev)->setGateway(*gateway))
                return badAddress;
        }
        if (dev->kind() == DeviceKind::Pc && d["dhcpClient"].toBool(false))
            static_cast<Pc *>(dev)->setDhcpEnabled(true); // asks once its cable is connected
        if (d.contains("dhcp")) {
            DhcpServer *server = router ? &router->dhcpServer()
                : dev->kind() == DeviceKind::Pc ? static_cast<Pc *>(dev)->dhcpServer() : nullptr;
            if (!server || !dhcpFromJson(d["dhcp"].toObject(), *server))
                return Result::fail(QString("Invalid DHCP configuration in device %1").arg(dev->name));
        }
        if (router) {
            for (const QJsonValue &routeValue : d["routes"].toArray()) {
                const QJsonObject r = routeValue.toObject();
                const auto network = Ipv4Address::parse(r["network"].toString());
                const auto nextHop = Ipv4Address::parse(r["nextHop"].toString());
                const int prefix = r["prefix"].toInt(-1);
                if (!network || !nextHop || prefix < 0 || prefix > 32
                    || !router->addStaticRoute(Ipv4Network(*network, prefix), *nextHop))
                    return badAddress;
            }
        }
    }

    for (const QJsonValue &value : json["links"].toArray()) {
        const QJsonObject l = value.toObject();
        Interface *ends[2] = {nullptr, nullptr};
        const char *keys[2] = {"a", "b"};
        for (int n = 0; n < 2; ++n) {
            const QJsonObject e = l[keys[n]].toObject();
            if (Device *dev = t.device(e["device"].toInt(-1)))
                ends[n] = dev->interface(e["interface"].toString());
        }
        if (!ends[0] || !ends[1])
            return Result::fail("Link refers to unknown device or interface");
        if (l["cable"].toString() == cableTypeName(CableType::Placeholder)) {
            if (!t.connectPlaceholder(*ends[0], *ends[1], l["ptMedium"].toString(), l["ptCableType"].toString()))
                return Result::fail("Link refers to unknown device or interface");
            continue;
        }
        // Files from before cable types existed get the right cable automatically.
        std::optional<CableType> cable;
        if (l.contains("cable")) {
            cable = cableTypeFromName(l["cable"].toString());
            if (!cable || *cable == CableType::Wireless)
                return Result::fail(QString("Unknown cable type %1").arg(l["cable"].toString()));
        }
        if (!t.connect(*ends[0], *ends[1], cable))
            return Result::fail("Link refers to unknown device or interface");
    }
    return Result::success();
}

Result fromJson(const QJsonObject &json, Topology &target, QStringList *warnings)
{
    QStringList lost;
    const QJsonObject file = migrateToV3(json, &lost); // unchanged unless version 1 or 2
    {
        // Dry run: devices keep a reference to their topology, so a validated scratch
        // copy cannot simply be swapped in.
        Topology scratch;
        const Result check = build(file, scratch);
        if (!check)
            return check;
    }
    const auto notify = std::move(target.onChanged);
    target.onChanged = nullptr; // one notification for the whole load
    target.clear();
    const Result result = build(file, target);
    target.onChanged = notify;
    target.notifyChanged();
    if (warnings && result)
        warnings->append(lost);
    return result;
}

} // namespace sim
