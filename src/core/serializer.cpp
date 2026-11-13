#include "core/serializer.h"

#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/router.h"
#include "core/switch.h"

#include <QJsonArray>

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

QJsonObject toJson(const Topology &topology)
{
    QJsonArray devices;
    for (const auto &dev : topology.devices()) {
        QJsonObject d;
        d["id"] = dev->id();
        d["kind"] = kindName(dev->kind());
        d["model"] = dev->model().id;
        QJsonArray modules;
        for (int n = 0; n < dev->model().slotCount; ++n) {
            const int slot = dev->model().firstSlot + n;
            if (!dev->moduleInSlot(slot).isEmpty())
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
        if (multilayer)
            d["ipRouting"] = static_cast<const MultilayerSwitch *>(dev.get())->ipRouting;
        d["hostname"] = dev->hostname;
        d["x"] = dev->x;
        d["y"] = dev->y;
        QJsonArray interfaces;
        for (const auto &iface : dev->interfaces()) {
            if (dev->kind() == DeviceKind::AccessPoint && iface->media == PortMedia::Wireless)
                continue; // radio ports carry no configuration of their own
            QJsonObject i;
            i["name"] = iface->name;
            i["adminUp"] = iface->adminUp;
            if (!iface->description.isEmpty())
                i["description"] = iface->description;
            if (multilayer)
                i["switchport"] = iface->switchport;
            if (iface->clockRate != 0)
                i["clockRate"] = qint64(iface->clockRate);
            if (iface->media == PortMedia::Wireless) {
                i["ssid"] = iface->ssid;
                i["wirelessKey"] = iface->wirelessKey;
            }
            if (iface->hasAddress) {
                i["address"] = iface->address.toString();
                i["prefix"] = iface->prefix;
            }
            interfaces.append(i);
        }
        d["interfaces"] = interfaces;
        if (dev->kind() == DeviceKind::Pc) {
            const Pc *pc = static_cast<const Pc *>(dev.get());
            if (pc->hasGateway)
                d["gateway"] = pc->gateway.toString();
        } else if (const Router *router = dynamic_cast<const Router *>(dev.get())) {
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
        if (auto *mls = dynamic_cast<MultilayerSwitch *>(dev))
            mls->ipRouting = d["ipRouting"].toBool(false);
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
            if (!iface)
                return Result::fail(QString("Unknown interface %1 in device %2")
                                        .arg(i["name"].toString(), dev->hostname));
            iface->adminUp = i["adminUp"].toBool(iface->adminUp);
            iface->description = i["description"].toString();
            iface->clockRate = quint32(i["clockRate"].toInteger(0));
            iface->ssid = i["ssid"].toString();
            iface->wirelessKey = i["wirelessKey"].toString();
            if (dev->kind() == DeviceKind::MultilayerSwitch)
                iface->switchport = i["switchport"].toBool(true);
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
