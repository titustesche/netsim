#include "core/serializer.h"

#include "core/pc.h"
#include "core/router.h"

#include <QJsonArray>

namespace sim {

static QString kindName(DeviceKind kind)
{
    switch (kind) {
    case DeviceKind::Pc: return "pc";
    case DeviceKind::Switch: return "switch";
    case DeviceKind::Router: return "router";
    }
    return {};
}

static std::optional<DeviceKind> kindFromName(const QString &name)
{
    if (name == "pc") return DeviceKind::Pc;
    if (name == "switch") return DeviceKind::Switch;
    if (name == "router") return DeviceKind::Router;
    return std::nullopt;
}

QJsonObject toJson(const Topology &topology)
{
    QJsonArray devices;
    for (const auto &dev : topology.devices()) {
        QJsonObject d;
        d["id"] = dev->id();
        d["kind"] = kindName(dev->kind());
        d["hostname"] = dev->hostname;
        d["x"] = dev->x;
        d["y"] = dev->y;
        QJsonArray interfaces;
        for (const auto &iface : dev->interfaces()) {
            QJsonObject i;
            i["name"] = iface->name;
            i["adminUp"] = iface->adminUp;
            if (!iface->description.isEmpty())
                i["description"] = iface->description;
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
        } else if (dev->kind() == DeviceKind::Router) {
            QJsonArray routes;
            for (const Route &route : static_cast<const Router *>(dev.get())->staticRoutes()) {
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
        const auto end = [](const Interface *iface) {
            QJsonObject e;
            e["device"] = iface->device->id();
            e["interface"] = iface->name;
            return e;
        };
        QJsonObject link;
        link["a"] = end(l->a);
        link["b"] = end(l->b);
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
    if (json["version"].toInt(-1) != kFileVersion)
        return Result::fail("Unsupported file version");

    for (const QJsonValue &value : json["devices"].toArray()) {
        const QJsonObject d = value.toObject();
        const auto kind = kindFromName(d["kind"].toString());
        const int id = d["id"].toInt(-1);
        if (!kind || id <= 0)
            return Result::fail("Not a network file");
        Device *dev = t.addDeviceWithId(*kind, id);
        if (!dev)
            return Result::fail(QString("Duplicate device id %1").arg(id));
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
            if (!i.contains("address"))
                continue;
            const auto address = Ipv4Address::parse(i["address"].toString());
            const int prefix = i["prefix"].toInt(-1);
            if (!address)
                return badAddress;
            Result set = Result::fail({});
            if (dev->kind() == DeviceKind::Pc)
                set = static_cast<Pc *>(dev)->setAddress(*address, prefix);
            else if (dev->kind() == DeviceKind::Router)
                set = static_cast<Router *>(dev)->setInterfaceAddress(*iface, *address, prefix);
            if (!set)
                return badAddress;
        }

        if (dev->kind() == DeviceKind::Pc && d.contains("gateway")) {
            const auto gateway = Ipv4Address::parse(d["gateway"].toString());
            if (!gateway || !static_cast<Pc *>(dev)->setGateway(*gateway))
                return badAddress;
        }
        if (dev->kind() == DeviceKind::Router) {
            for (const QJsonValue &routeValue : d["routes"].toArray()) {
                const QJsonObject r = routeValue.toObject();
                const auto network = Ipv4Address::parse(r["network"].toString());
                const auto nextHop = Ipv4Address::parse(r["nextHop"].toString());
                const int prefix = r["prefix"].toInt(-1);
                if (!network || !nextHop || prefix < 0 || prefix > 32
                    || !static_cast<Router *>(dev)->addStaticRoute(Ipv4Network(*network, prefix), *nextHop))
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
        if (!ends[0] || !ends[1] || !t.connect(*ends[0], *ends[1]))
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
