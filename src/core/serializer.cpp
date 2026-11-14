#include "core/serializer.h"

#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/router.h"
#include "core/switch.h"

#include <QJsonArray>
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

QJsonObject toJson(const Topology &topology)
{
    QJsonArray devices;
    for (const auto &dev : topology.devices()) {
        QJsonObject d;
        d["id"] = dev->id();
        d["kind"] = kindName(dev->kind());
        d["model"] = dev->model().id;
        // Slot index -> module; a slot emptied of its default module is written as "".
        QJsonArray modules;
        for (int slot = 0; slot < dev->model().slotCount(); ++slot) {
            if (!dev->moduleInSlot(slot).isEmpty() || !dev->model().defaultModules[size_t(slot)].isEmpty())
                modules.append(QJsonObject{{"slot", slot}, {"module", dev->moduleInSlot(slot)}});
        }
        if (!modules.isEmpty())
            d["modules"] = modules;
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
        links.append(link);
    }

    QJsonObject root;
    root["version"] = kFileVersion;
    root["devices"] = devices;
    root["links"] = links;
    return root;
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
        // Files from before device models existed only name the kind.
        const DeviceModel *model = d.contains("model") ? findModel(d["model"].toString()) : defaultModel(*kind);
        if (!model || model->kind != *kind)
            return Result::fail(QString("Unknown device model %1").arg(d["model"].toString()));
        Device *dev = t.addDeviceWithId(*model, id);
        if (!dev)
            return Result::fail(QString("Duplicate device id %1").arg(id));
        for (const QJsonValue &moduleValue : d["modules"].toArray()) {
            const QJsonObject m = moduleValue.toObject();
            const Result fitted = t.setModule(*dev, m["slot"].toInt(-1), m["module"].toString());
            if (!fitted)
                return fitted;
        }
        Router *router = dynamic_cast<Router *>(dev); // routers and multilayer switches
        auto *mls = dynamic_cast<MultilayerSwitch *>(dev);
        if (mls) {
            mls->ipRouting = mls->isLayer3() && d["ipRouting"].toBool(false);
            for (const QJsonValue &vlanValue : d["vlans"].toArray()) {
                const QJsonObject v = vlanValue.toObject();
                if (!mls->createVlan(v["id"].toInt(-1), v["name"].toString()))
                    return Result::fail(QString("Invalid VLAN in device %1").arg(dev->hostname));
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
        dev->x = d["x"].toDouble();
        dev->y = d["y"].toDouble();
        const Result badAddress = Result::fail(QString("Invalid address in device %1").arg(dev->hostname));

        for (const QJsonValue &ifaceValue : d["interfaces"].toArray()) {
            const QJsonObject i = ifaceValue.toObject();
            Interface *iface = dev->interface(i["name"].toString());
            // Virtual interfaces are created from their description.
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
                                        .arg(i["name"].toString(), dev->hostname));
            iface->adminUp = i["adminUp"].toBool(iface->adminUp);
            iface->description = i["description"].toString();
            iface->clockRate = quint32(i["clockRate"].toInteger(0));
            iface->ssid = i["ssid"].toString();
            iface->wirelessKey = i["wirelessKey"].toString();
            if (dev->kind() == DeviceKind::MultilayerSwitch && !iface->isVirtual())
                iface->switchport = i["switchport"].toBool(true);
            if (iface->switchport) {
                iface->mode = i["mode"].toString() == "trunk" ? SwitchportMode::Trunk : SwitchportMode::Access;
                iface->accessVlan = i["accessVlan"].toInt(1);
                iface->nativeVlan = i["nativeVlan"].toInt(1);
                iface->allowedVlans.clear();
                for (const QJsonValue &allowed : i["allowedVlans"].toArray())
                    iface->allowedVlans.insert(allowed.toInt());
                if (!MultilayerSwitch::validVlanId(iface->accessVlan) || !MultilayerSwitch::validVlanId(iface->nativeVlan))
                    return Result::fail(QString("Invalid VLAN in device %1").arg(dev->hostname));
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
                return Result::fail(QString("Invalid DHCP configuration in device %1").arg(dev->hostname));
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

Result fromJson(const QJsonObject &json, Topology &target)
{
    {
        // Dry run: devices keep a reference to their topology, so a validated scratch
        // copy cannot simply be swapped in.
        Topology scratch;
        const Result check = build(json, scratch);
        if (!check)
            return check;
    }
    const auto notify = std::move(target.onChanged);
    target.onChanged = nullptr; // one notification for the whole load
    target.clear();
    const Result result = build(json, target);
    target.onChanged = notify;
    target.notifyChanged();
    return result;
}

} // namespace sim
