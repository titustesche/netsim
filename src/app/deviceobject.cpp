#include "app/deviceobject.h"

#include "app/terminalobject.h"
#include "app/topologycontroller.h"
#include "cli/iossession.h"
#include "cli/pcshell.h"
#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/topology.h"
#include "core/router.h"
#include "core/switch.h"

#include <QRegularExpression>

using namespace sim;

DeviceObject::DeviceObject(Device *device, TopologyController *controller)
    : QObject(controller), m_device(device), m_controller(controller), m_id(device->id())
{
    m_icon = device->model().icon;
    m_model = device->model().displayName;
    std::unique_ptr<TerminalSession> session;
    switch (device->kind()) {
    case DeviceKind::Pc:
        m_kind = "pc";
        session = std::make_unique<PcShell>(*static_cast<Pc *>(device));
        break;
    case DeviceKind::Hub:
        m_kind = "hub"; // a repeater has nothing to configure
        break;
    case DeviceKind::AccessPoint:
        m_kind = "accesspoint"; // configured through its panel only
        break;
    case DeviceKind::Switch:
        m_kind = "switch";
        session = std::make_unique<IosSession>(*device);
        break;
    case DeviceKind::MultilayerSwitch:
        m_kind = "l3switch";
        session = std::make_unique<IosSession>(*device);
        break;
    case DeviceKind::Router:
        m_kind = "router";
        session = std::make_unique<IosSession>(*device);
        break;
    }
    if (session)
        m_terminal = new TerminalObject(std::move(session), device->kind() != DeviceKind::Pc, this);
}

DeviceObject::~DeviceObject() = default;

void DeviceObject::detach()
{
    if (m_terminal)
        m_terminal->shutdown();
    m_device = nullptr;
}

QString DeviceObject::kind() const { return m_kind; }
QString DeviceObject::hostname() const { return m_device ? m_device->hostname : QString(); }
qreal DeviceObject::x() const { return m_device ? m_device->x : 0; }
qreal DeviceObject::y() const { return m_device ? m_device->y : 0; }
QObject *DeviceObject::terminal() const { return m_terminal; }

static QString subnetInfo(const Interface &iface)
{
    const Ipv4Network net = iface.network();
    if (net.prefix() == 32)
        return QString("Host route %1").arg(net.toString());
    if (net.prefix() == 31)
        return QString("Point-to-point %1 · %2 – %3")
            .arg(net.toString(), net.firstHost().toString(), net.lastHost().toString());
    return QString("Network %1 · Hosts %2 – %3 · Broadcast %4")
        .arg(net.toString(), net.firstHost().toString(), net.lastHost().toString(), net.broadcast().toString());
}

QVariantList DeviceObject::interfaces() const
{
    QVariantList list;
    if (!m_device)
        return list;
    for (const auto &iface : m_device->interfaces()) {
        QVariantMap m;
        m["name"] = iface->name;
        m["shortName"] = iface->shortName();
        m["mac"] = iface->mac.toString();
        m["ip"] = iface->hasAddress ? iface->address.toString() : QString();
        m["prefix"] = iface->hasAddress ? iface->prefix : 0;
        m["mask"] = iface->hasAddress ? iface->network().mask().toString() : QString();
        m["adminUp"] = iface->adminUp;
        m["operUp"] = iface->isUp();
        m["connected"] = iface->link != nullptr;
        const Interface *peer = iface->peer();
        m["peer"] = peer ? QString("%1 %2").arg(peer->device->hostname, peer->shortName()) : QString();
        m["subnetInfo"] = iface->hasAddress ? subnetInfo(*iface) : QString();
        m["description"] = iface->description;
        m["media"] = portMediaName(iface->media);
        m["switchport"] = iface->switchport;
        // May this port carry an IP address?
        m["routable"] = m_device->ipStack() != nullptr && !iface->switchport;
        m["slot"] = iface->slot;
        list << m;
    }
    return list;
}

QString DeviceObject::gateway() const
{
    if (!m_device || m_device->kind() != DeviceKind::Pc)
        return {};
    const Pc *pc = static_cast<const Pc *>(m_device);
    return pc->hasGateway ? pc->gateway.toString() : QString();
}

QVariantList DeviceObject::routes() const
{
    QVariantList list;
    const Router *router = dynamic_cast<const Router *>(m_device);
    if (!router)
        return list;
    const std::vector<Route> active = router->routingTable();
    for (const Route &route : router->staticRoutes()) {
        bool isActive = false;
        for (const Route &a : active)
            isActive = isActive || (!a.connected && a.network == route.network && a.nextHop == route.nextHop);
        QVariantMap m;
        m["network"] = route.network.toString();
        m["nextHop"] = route.nextHop.toString();
        m["active"] = isActive;
        list << m;
    }
    return list;
}

QVariantList DeviceObject::arpTable() const
{
    QVariantList list;
    if (!m_device)
        return list;
    IpStack *stack = m_device->ipStack();
    if (!stack)
        return list;
    for (const auto &entry : stack->arpTable()) {
        QVariantMap m;
        m["ip"] = entry.ip.toString();
        m["mac"] = entry.mac.toString();
        m["port"] = entry.iface->shortName();
        list << m;
    }
    return list;
}

QVariantList DeviceObject::macTable() const
{
    QVariantList list;
    if (!m_device)
        return list;
    std::vector<Bridge::Entry> entries;
    if (m_device->kind() == DeviceKind::Switch)
        entries = static_cast<const Switch *>(m_device)->macTable();
    else if (const auto *mls = dynamic_cast<const MultilayerSwitch *>(m_device))
        entries = mls->bridge().table();
    else if (m_device->kind() == DeviceKind::AccessPoint)
        entries = static_cast<const AccessPoint *>(m_device)->macTable();
    for (const auto &entry : entries) {
        QVariantMap m;
        m["mac"] = entry.mac.toString();
        m["port"] = entry.port->shortName();
        list << m;
    }
    return list;
}

void DeviceObject::setPosition(qreal x, qreal y)
{
    if (!m_device)
        return;
    m_device->x = x;
    m_device->y = y;
    emit positionChanged();
    m_device->topology().positionsChanged(); // wireless computers may come into or go out of range
    m_controller->markDirty();
}

QString DeviceObject::setHostname(const QString &name)
{
    if (!m_device)
        return {};
    static const QRegularExpression valid("^[A-Za-z][A-Za-z0-9_-]{0,62}$");
    const QString trimmed = name.trimmed();
    if (!valid.match(trimmed).hasMatch())
        return "Use letters, digits, - and _, starting with a letter";
    m_device->hostname = trimmed;
    m_device->topology().notifyChanged();
    return {};
}

QString DeviceObject::setAddress(const QString &interfaceName, const QString &ipText, const QString &maskText)
{
    if (!m_device)
        return {};
    Interface *iface = m_device->interface(interfaceName);
    if (!iface)
        return "Unknown interface";
    Router *router = dynamic_cast<Router *>(m_device); // routers and layer 3 switches
    if (m_device->kind() != DeviceKind::Pc && !router)
        return "Switch ports have no IP address";

    if (ipText.trimmed().isEmpty()) {
        if (m_device->kind() == DeviceKind::Pc)
            static_cast<Pc *>(m_device)->clearAddress();
        else
            router->clearInterfaceAddress(*iface);
        return {};
    }
    const auto address = Ipv4Address::parse(ipText);
    if (!address)
        return "Not a valid IPv4 address (expected e.g. 192.168.1.10)";
    const auto prefix = Ipv4Network::parsePrefixOrMask(maskText);
    if (!prefix)
        return "Not a valid subnet mask (use e.g. 255.255.255.0 or /24)";
    const Result result = m_device->kind() == DeviceKind::Pc
        ? static_cast<Pc *>(m_device)->setAddress(*address, *prefix)
        : router->setInterfaceAddress(*iface, *address, *prefix);
    return result.error;
}

void DeviceObject::setAdminUp(const QString &interfaceName, bool up)
{
    if (!m_device)
        return;
    if (Interface *iface = m_device->interface(interfaceName))
        m_device->setAdminUp(*iface, up);
}

QString DeviceObject::setGateway(const QString &text)
{
    if (!m_device || m_device->kind() != DeviceKind::Pc)
        return {};
    Pc *pc = static_cast<Pc *>(m_device);
    if (text.trimmed().isEmpty())
        return pc->setGateway(std::nullopt).error;
    const auto gateway = Ipv4Address::parse(text);
    if (!gateway)
        return "Not a valid IPv4 address";
    return pc->setGateway(*gateway).error;
}

QString DeviceObject::addRoute(const QString &networkText, const QString &maskText, const QString &nextHopText)
{
    Router *router = dynamic_cast<Router *>(m_device);
    if (!router)
        return {};
    const auto network = Ipv4Address::parse(networkText);
    if (!network)
        return "Not a valid network address";
    const auto prefix = Ipv4Network::parsePrefixOrMask(maskText);
    if (!prefix)
        return "Not a valid subnet mask (use e.g. 255.255.255.0 or /24)";
    const Ipv4Network destination(*network, *prefix);
    if (destination.address() != *network)
        return QString("%1 is not a network address for /%2 — did you mean %3?")
            .arg(network->toString()).arg(*prefix).arg(destination.address().toString());
    const auto nextHop = Ipv4Address::parse(nextHopText);
    if (!nextHop || nextHop->isNull())
        return "Not a valid next hop address";
    if (router->ip().isLocalAddress(*nextHop))
        return "The next hop must be the neighbouring router, not this one";
    return router->addStaticRoute(destination, *nextHop).error;
}

void DeviceObject::removeRoute(int index)
{
    Router *router = dynamic_cast<Router *>(m_device);
    if (!router)
        return;
    if (index < 0 || index >= int(router->staticRoutes().size()))
        return;
    const Route route = router->staticRoutes()[size_t(index)];
    router->removeStaticRoute(route.network, route.nextHop);
}

bool DeviceObject::ipRouting() const
{
    const Router *router = dynamic_cast<const Router *>(m_device);
    return router && router->ipRouting;
}

QVariantList DeviceObject::moduleSlots() const
{
    QVariantList list;
    if (!m_device)
        return list;
    const DeviceModel &model = m_device->model();
    QVariantList options;
    for (const ModuleSpec *module : modulesFor(model))
        options << QVariantMap{{"id", module->id}, {"description", module->description}};
    for (int n = 0; n < model.slotCount; ++n) {
        const int slot = model.firstSlot + n;
        list << QVariantMap{{"slot", slot}, {"module", m_device->moduleInSlot(slot)}, {"options", options},
                            {"required", m_device->kind() == DeviceKind::Pc}};
    }
    return list;
}

QString DeviceObject::setModule(int slot, const QString &moduleId)
{
    if (!m_device)
        return {};
    return m_device->topology().setModule(*m_device, slot, moduleId).error;
}

void DeviceObject::setSwitchport(const QString &interfaceName, bool switchport)
{
    auto *mls = dynamic_cast<MultilayerSwitch *>(m_device);
    if (!mls)
        return;
    if (Interface *iface = mls->interface(interfaceName))
        mls->setSwitchport(*iface, switchport);
}

void DeviceObject::setIpRouting(bool enabled)
{
    if (auto *mls = dynamic_cast<MultilayerSwitch *>(m_device))
        mls->setIpRouting(enabled);
}

// The wireless network card of a computer, if it has one.
static Interface *wirelessCard(Device *device)
{
    if (!device || device->kind() != DeviceKind::Pc)
        return nullptr;
    Interface *nic = device->interfaces().front().get();
    return nic->media == PortMedia::Wireless ? nic : nullptr;
}
static AccessPoint *accessPoint(Device *device)
{
    return device && device->kind() == DeviceKind::AccessPoint ? static_cast<AccessPoint *>(device) : nullptr;
}

bool DeviceObject::wireless() const
{
    return accessPoint(m_device) || wirelessCard(m_device);
}

QString DeviceObject::ssid() const
{
    if (const AccessPoint *ap = accessPoint(m_device))
        return ap->ssid;
    const Interface *card = wirelessCard(m_device);
    return card ? card->ssid : QString();
}

QString DeviceObject::wirelessKey() const
{
    if (const AccessPoint *ap = accessPoint(m_device))
        return ap->wirelessKey;
    const Interface *card = wirelessCard(m_device);
    return card ? card->wirelessKey : QString();
}

qreal DeviceObject::range() const
{
    const AccessPoint *ap = accessPoint(m_device);
    return ap ? ap->range : 0;
}

bool DeviceObject::radioEnabled() const
{
    const AccessPoint *ap = accessPoint(m_device);
    return ap && ap->radioEnabled;
}

int DeviceObject::wirelessClients() const
{
    if (const AccessPoint *ap = accessPoint(m_device))
        return ap->clientCount();
    const Interface *card = wirelessCard(m_device);
    return card && card->link ? 1 : 0;
}

QString DeviceObject::setWireless(const QString &ssid, const QString &key)
{
    if (ssid.trimmed().size() > 32)
        return "A network name has at most 32 characters";
    if (!key.isEmpty() && (key.size() < 8 || key.size() > 63))
        return "A key has 8 to 63 characters (leave it empty for an open network)";
    if (AccessPoint *ap = accessPoint(m_device)) {
        if (ssid.trimmed().isEmpty())
            return "An access point needs a network name";
        ap->setWireless(ssid, key);
    } else if (Interface *card = wirelessCard(m_device)) {
        card->ssid = ssid.trimmed();
        card->wirelessKey = key;
        m_device->topology().notifyChanged();
    }
    return {};
}

void DeviceObject::setRange(qreal range)
{
    if (AccessPoint *ap = accessPoint(m_device))
        ap->setRange(range);
}

void DeviceObject::setRadioEnabled(bool enabled)
{
    if (AccessPoint *ap = accessPoint(m_device))
        ap->setRadioEnabled(enabled);
}
