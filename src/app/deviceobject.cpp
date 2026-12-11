#include "app/deviceobject.h"

#include "app/terminalobject.h"
#include "app/topologycontroller.h"
#include "cli/iossession.h"
#include "cli/pcshell.h"
#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/placeholder.h"
#include "core/topology.h"
#include "core/router.h"
#include "core/switch.h"

#include <QRegularExpression>
#include <algorithm>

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
    case DeviceKind::Placeholder: {
        m_kind = "placeholder"; // kept, not simulated: a name and a position, nothing to configure
        const auto *placeholder = static_cast<const PlaceholderDevice *>(device);
        m_model = placeholder->ptModel;
        m_notSimulated = QString("Not simulated yet: %1 %2").arg(placeholder->ptType, placeholder->ptModel).trimmed();
        break;
    }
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
QString DeviceObject::name() const { return m_device ? m_device->name : QString(); }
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
        m["peer"] = peer ? QString("%1 %2").arg(peer->device->name, peer->shortName()) : QString();
        m["subnetInfo"] = iface->hasAddress ? subnetInfo(*iface) : QString();
        m["description"] = iface->description;
        m["media"] = portMediaName(iface->media);
        m["switchport"] = iface->switchport;
        // May this port carry an IP address?
        m["routable"] = m_device->ipStack() != nullptr && !iface->switchport && iface->media != PortMedia::Other;
        m["slot"] = iface->slot;
        // Virtual interfaces: a router subinterface or a switch's VLAN interface.
        m["virtual"] = iface->isVirtual();
        m["subinterface"] = iface->parent != nullptr;
        m["vlanInterface"] = iface->svi > 0;
        m["vlan"] = iface->parent ? iface->dot1q : iface->svi;
        m["parent"] = iface->parent ? iface->parent->name : QString();
        // Switchport VLAN settings
        m["trunk"] = iface->mode == SwitchportMode::Trunk;
        m["accessVlan"] = iface->accessVlan;
        m["nativeVlan"] = iface->nativeVlan;
        QList<int> allowed(iface->allowedVlans.begin(), iface->allowedVlans.end());
        std::sort(allowed.begin(), allowed.end());
        QStringList allowedText;
        for (int v : allowed)
            allowedText << QString::number(v);
        m["allowedVlans"] = allowedText.isEmpty() ? QString("all") : allowedText.join(',');
        m["helper"] = iface->hasHelper ? iface->helperAddress.toString() : QString();
        list << m;
    }
    return list;
}

QString DeviceObject::gateway() const
{
    if (m_device && m_device->kind() == DeviceKind::Switch) {
        const auto &routes = static_cast<const Switch *>(m_device)->staticRoutes();
        return routes.empty() ? QString() : routes.front().nextHop.toString();
    }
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

QString DeviceObject::setName(const QString &name)
{
    if (!m_device)
        return {};
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty())
        return "The name cannot be empty";
    if (trimmed.size() > 64)
        return "The name can have at most 64 characters";
    m_device->name = trimmed;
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
    if (iface->media == PortMedia::Other)
        return QString("%1 is not simulated yet").arg(iface->name);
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
    if (m_device && m_device->kind() == DeviceKind::Switch) {
        // "ip default-gateway": the one route a layer 2 switch has, for its own traffic.
        auto *sw = static_cast<Switch *>(m_device);
        std::optional<Ipv4Address> gateway;
        if (!text.trimmed().isEmpty()) {
            gateway = Ipv4Address::parse(text);
            if (!gateway || gateway->isNull())
                return "Not a valid IPv4 address";
        }
        for (const Route &old : std::vector<Route>(sw->staticRoutes()))
            sw->removeStaticRoute(old.network, old.nextHop);
        return gateway ? sw->addStaticRoute(Ipv4Network(Ipv4Address(), 0), *gateway).error : QString();
    }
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
    for (int slot = 0; slot < model.slotCount(); ++slot) {
        const QString module = m_device->moduleInSlot(slot);
        QVariantList options;
        bool offered = module.isEmpty();
        for (const ModuleSpec *spec : offeredModulesFor(model, slot)) {
            options << QVariantMap{{"id", spec->id}, {"description", spec->description}};
            offered = offered || spec->id == module;
        }
        if (!offered) // fitted, but not one NetSim offers (no library copy, an SFP)
            options << QVariantMap{{"id", module}, {"description", QStringLiteral("kept from the opened file")}};
        // A module NetSim keeps but does not simulate: shown as it is, removable and replaceable
        // like any other (design §7).
        const QString kept = module.isEmpty() ? m_device->unsimulatedModule(slot) : QString();
        const bool known = !m_device->unsimulatedModules.value(slot).isEmpty(); // else only its ports are known
        if (kept.isEmpty() && module.isEmpty() && options.isEmpty())
            continue; // nothing to choose (SFP slots, the access point's wired port)
        list << QVariantMap{{"slot", slot},
                            {"label", model.moduleSlots[size_t(slot)].label},
                            {"module", kept.isEmpty() ? module : known ? kept : QString()},
                            {"moduleLabel", kept.isEmpty() ? QString()
                                            : known        ? kept + " (not simulated)"
                                                           : QStringLiteral("A module NetSim does not simulate")},
                            {"options", options},
                            {"required", !m_device->slotMayBeEmpty(slot)},
                            {"unsimulated", !kept.isEmpty()}};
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

// ---- DHCP ----

static Pc *asPc(Device *device)
{
    return device && device->kind() == DeviceKind::Pc ? static_cast<Pc *>(device) : nullptr;
}

static DhcpServer *dhcpServerOf(Device *device)
{
    if (Pc *pc = asPc(device))
        return pc->dhcpServer();
    if (Router *router = dynamic_cast<Router *>(device))
        return &router->dhcpServer();
    return nullptr;
}

bool DeviceObject::dhcpClient() const
{
    const Pc *pc = asPc(m_device);
    return pc && pc->dhcpEnabled();
}

QString DeviceObject::dhcpState() const
{
    const Pc *pc = asPc(m_device);
    if (!pc || !pc->dhcpEnabled())
        return "idle";
    switch (pc->dhcp().state()) {
    case DhcpClient::Idle: return "idle";
    case DhcpClient::Discovering:
    case DhcpClient::Requesting: return "asking";
    case DhcpClient::Bound: return "bound";
    case DhcpClient::Failed: return "failed";
    }
    return "idle";
}

QString DeviceObject::dhcpStatus() const
{
    const Pc *pc = asPc(m_device);
    if (!pc || !pc->dhcpEnabled())
        return {};
    const DhcpClient &client = pc->dhcp();
    switch (client.state()) {
    case DhcpClient::Idle:
        return pc->nic().isUp() ? "No address. Press Renew to ask a DHCP server."
                                : "Waiting for a connection before asking for an address.";
    case DhcpClient::Discovering:
    case DhcpClient::Requesting:
        return "Asking for an address…";
    case DhcpClient::Bound:
        return QString("Address from DHCP server %1%2")
            .arg(client.server().toString(),
                 client.dnsServer().isNull() ? QString() : QString(" · DNS %1").arg(client.dnsServer().toString()));
    case DhcpClient::Failed:
        return "No DHCP server answered, so the computer gave itself a 169.254.x.x address. "
               "It tries again when the network changes.";
    }
    return {};
}

bool DeviceObject::hasDhcpServer() const
{
    return dhcpServerOf(m_device) != nullptr;
}

QVariantList DeviceObject::dhcpPools() const
{
    QVariantList list;
    const DhcpServer *server = dhcpServerOf(m_device);
    if (!server)
        return list;
    for (const DhcpPool &pool : server->pools()) {
        QStringList parts;
        if (pool.hasNetwork)
            parts << QString("%1 – %2").arg(pool.network.firstHost().toString(), pool.network.lastHost().toString());
        else
            parts << "no network yet";
        if (!pool.defaultRouter.isNull())
            parts << "gateway " + pool.defaultRouter.toString();
        if (!pool.dnsServer.isNull())
            parts << "DNS " + pool.dnsServer.toString();
        QVariantMap m;
        m["name"] = pool.name;
        m["network"] = pool.hasNetwork ? pool.network.toString() : QString();
        m["router"] = pool.defaultRouter.isNull() ? QString() : pool.defaultRouter.toString();
        m["dns"] = pool.dnsServer.isNull() ? QString() : pool.dnsServer.toString();
        m["summary"] = parts.join(" · ");
        list << m;
    }
    return list;
}

QVariantList DeviceObject::dhcpExcluded() const
{
    QVariantList list;
    const DhcpServer *server = dhcpServerOf(m_device);
    if (!server)
        return list;
    for (const DhcpServer::Range &range : server->excluded()) {
        QVariantMap m;
        m["low"] = range.low.toString();
        m["high"] = range.high.toString();
        m["text"] = range.low == range.high ? range.low.toString()
                                             : QString("%1 – %2").arg(range.low.toString(), range.high.toString());
        list << m;
    }
    return list;
}

QVariantList DeviceObject::dhcpLeases() const
{
    QVariantList list;
    const DhcpServer *server = dhcpServerOf(m_device);
    if (!server)
        return list;
    std::vector<DhcpBinding> bindings = server->bindings();
    std::sort(bindings.begin(), bindings.end(), [](const DhcpBinding &a, const DhcpBinding &b) { return a.address < b.address; });
    for (const DhcpBinding &binding : bindings) {
        QVariantMap m;
        m["ip"] = binding.address.toString();
        m["mac"] = binding.mac.toString();
        m["pool"] = binding.pool;
        list << m;
    }
    return list;
}

void DeviceObject::setDhcpClient(bool enabled)
{
    if (Pc *pc = asPc(m_device))
        pc->setDhcpEnabled(enabled);
}

void DeviceObject::renewDhcp()
{
    if (Pc *pc = asPc(m_device)) {
        pc->renewDhcp();
        emit tablesChanged();
    }
}

QString DeviceObject::setDhcpPool(const QString &nameText, const QString &networkText, const QString &maskText,
                                  const QString &gatewayText, const QString &dnsText)
{
    DhcpServer *server = dhcpServerOf(m_device);
    if (!server)
        return {};
    static const QRegularExpression valid("^[A-Za-z0-9_-]{1,32}$");
    const QString name = nameText.trimmed();
    if (!valid.match(name).hasMatch())
        return "Give the pool a name of letters, digits, - and _";
    const auto address = Ipv4Address::parse(networkText.trimmed());
    if (!address)
        return "Not a valid network address (expected e.g. 192.168.1.0)";
    const auto prefix = Ipv4Network::parsePrefixOrMask(maskText.trimmed());
    if (!prefix)
        return "Not a valid subnet mask (use e.g. 255.255.255.0 or /24)";
    const Ipv4Network network(*address, *prefix);
    std::optional<Ipv4Address> gateway, dns;
    if (!gatewayText.trimmed().isEmpty()) {
        gateway = Ipv4Address::parse(gatewayText.trimmed());
        if (!gateway || gateway->isNull())
            return "Not a valid default gateway address";
        if (!network.contains(*gateway))
            return QString("The default gateway must be an address in %1").arg(network.toString());
    }
    if (!dnsText.trimmed().isEmpty()) {
        dns = Ipv4Address::parse(dnsText.trimmed());
        if (!dns || dns->isNull())
            return "Not a valid DNS server address";
    }
    // Validate the network before the pool is created, so a rejected one leaves nothing behind.
    const bool existed = server->pool(name) != nullptr;
    server->addPool(name);
    const Result set = server->setPoolNetwork(name, network);
    if (!set) {
        if (!existed)
            server->removePool(name);
        return set.error;
    }
    server->setPoolRouter(name, gateway);
    server->setPoolDns(name, dns);
    return {};
}

void DeviceObject::removeDhcpPool(const QString &name)
{
    if (DhcpServer *server = dhcpServerOf(m_device))
        server->removePool(name);
}

QString DeviceObject::addDhcpExcluded(const QString &lowText, const QString &highText)
{
    DhcpServer *server = dhcpServerOf(m_device);
    if (!server)
        return {};
    const auto low = Ipv4Address::parse(lowText.trimmed());
    const auto high = highText.trimmed().isEmpty() ? low : Ipv4Address::parse(highText.trimmed());
    if (!low || !high)
        return "Not a valid IPv4 address";
    return server->addExcluded(*low, *high).error;
}

void DeviceObject::removeDhcpExcluded(int index)
{
    DhcpServer *server = dhcpServerOf(m_device);
    if (!server || index < 0 || index >= int(server->excluded().size()))
        return;
    const DhcpServer::Range range = server->excluded()[size_t(index)];
    server->removeExcluded(range.low, range.high);
}

QString DeviceObject::setHelperAddress(const QString &interfaceName, const QString &serverText)
{
    Router *router = dynamic_cast<Router *>(m_device);
    Interface *iface = m_device ? m_device->interface(interfaceName) : nullptr;
    if (!router || !iface)
        return {};
    if (serverText.trimmed().isEmpty()) {
        router->setHelperAddress(*iface, std::nullopt);
        return {};
    }
    const auto server = Ipv4Address::parse(serverText.trimmed());
    if (!server || server->isNull())
        return "Not a valid IPv4 address";
    if (router->ip().isLocalAddress(*server))
        return "The helper address is the DHCP server on another network, not this device";
    router->setHelperAddress(*iface, *server);
    return {};
}

// ---- VLANs ----

static MultilayerSwitch *asSwitch(Device *device)
{
    return dynamic_cast<MultilayerSwitch *>(device);
}

// Parses a VLAN number typed by the user; `error` is set when it is not one.
static int parseVlan(const QString &text, QString *error)
{
    bool ok = false;
    const int vlan = text.trimmed().toInt(&ok);
    if (!ok || !MultilayerSwitch::validVlanId(vlan)) {
        *error = "A VLAN number is between 1 and 4094";
        return 0;
    }
    return vlan;
}

QVariantList DeviceObject::vlans() const
{
    QVariantList list;
    const MultilayerSwitch *sw = asSwitch(m_device);
    if (!sw)
        return list;
    for (auto it = sw->vlans().begin(); it != sw->vlans().end(); ++it) {
        QStringList ports;
        for (const auto &iface : m_device->interfaces()) {
            if (iface->switchport && iface->mode == SwitchportMode::Access && iface->accessVlan == it.key() && iface->link)
                ports << iface->shortName();
        }
        list << QVariantMap{{"id", it.key()}, {"name", it.value()}, {"ports", ports.join(", ")}};
    }
    return list;
}

QString DeviceObject::createVlan(const QString &id, const QString &name)
{
    MultilayerSwitch *sw = asSwitch(m_device);
    if (!sw)
        return {};
    QString error;
    const int vlan = parseVlan(id, &error);
    if (!error.isEmpty())
        return error;
    static const QRegularExpression valid("^[A-Za-z0-9_-]{0,32}$");
    if (!valid.match(name.trimmed()).hasMatch())
        return "A VLAN name is one word: letters, digits, - and _";
    return sw->createVlan(vlan, name).error;
}

QString DeviceObject::removeVlan(int id)
{
    MultilayerSwitch *sw = asSwitch(m_device);
    return sw ? sw->removeVlan(id).error : QString();
}

void DeviceObject::setPortMode(const QString &interfaceName, const QString &mode)
{
    MultilayerSwitch *sw = asSwitch(m_device);
    Interface *iface = sw ? sw->interface(interfaceName) : nullptr;
    if (iface && iface->switchport)
        sw->setTrunk(*iface, mode == "trunk");
}

QString DeviceObject::setAccessVlan(const QString &interfaceName, const QString &vlanText)
{
    MultilayerSwitch *sw = asSwitch(m_device);
    Interface *iface = sw ? sw->interface(interfaceName) : nullptr;
    if (!iface)
        return {};
    QString error;
    const int vlan = parseVlan(vlanText, &error);
    return error.isEmpty() ? sw->setAccessVlan(*iface, vlan).error : error;
}

QString DeviceObject::setNativeVlan(const QString &interfaceName, const QString &vlanText)
{
    MultilayerSwitch *sw = asSwitch(m_device);
    Interface *iface = sw ? sw->interface(interfaceName) : nullptr;
    if (!iface)
        return {};
    QString error;
    const int vlan = parseVlan(vlanText, &error);
    return error.isEmpty() ? sw->setNativeVlan(*iface, vlan).error : error;
}

QString DeviceObject::setAllowedVlans(const QString &interfaceName, const QString &list)
{
    MultilayerSwitch *sw = asSwitch(m_device);
    Interface *iface = sw ? sw->interface(interfaceName) : nullptr;
    if (!iface)
        return {};
    QSet<int> allowed;
    const QString text = list.trimmed();
    if (!text.isEmpty() && text.compare("all", Qt::CaseInsensitive) != 0) {
        for (const QString &part : text.split(',', Qt::SkipEmptyParts)) {
            bool okFirst = false, okLast = true;
            const int first = part.section('-', 0, 0).trimmed().toInt(&okFirst);
            const int last = part.contains('-') ? part.section('-', 1, 1).trimmed().toInt(&okLast) : first;
            if (!okFirst || !okLast || !MultilayerSwitch::validVlanId(first) || !MultilayerSwitch::validVlanId(last) || last < first)
                return "Use a list such as 10,20,30-35, or \"all\"";
            for (int v = first; v <= last; ++v)
                allowed.insert(v);
        }
    }
    sw->setAllowedVlans(*iface, allowed);
    return {};
}

QString DeviceObject::addSubinterface(const QString &parentName, const QString &vlanText)
{
    Router *router = dynamic_cast<Router *>(m_device);
    Interface *parent = router ? router->interface(parentName) : nullptr;
    if (!parent)
        return {};
    QString error;
    const int vlan = parseVlan(vlanText, &error);
    if (!error.isEmpty())
        return error;
    if (router->interface(QString("%1.%2").arg(parent->name).arg(vlan)))
        return QString("%1.%2 already exists").arg(parent->shortName()).arg(vlan);
    Interface *sub = nullptr;
    Result result = router->addSubinterface(*parent, vlan, &sub);
    if (result)
        result = router->setEncapsulation(*sub, vlan);
    if (!result && sub)
        router->removeSubinterface(*sub);
    return result.error;
}

QString DeviceObject::addVlanInterface(const QString &vlanText)
{
    MultilayerSwitch *sw = asSwitch(m_device);
    if (!sw)
        return {};
    QString error;
    const int vlan = parseVlan(vlanText, &error);
    if (!error.isEmpty())
        return error;
    if (sw->vlanInterfaceFor(vlan))
        return QString("Vlan%1 already exists").arg(vlan);
    Interface *iface = nullptr;
    const Result result = sw->createVlanInterface(vlan, &iface);
    if (result && iface)
        sw->setAdminUp(*iface, true); // in the form there is no reason to start it shut down
    return result.error;
}

void DeviceObject::removeVirtualInterface(const QString &interfaceName)
{
    Interface *iface = m_device ? m_device->interface(interfaceName) : nullptr;
    if (!iface)
        return;
    if (iface->parent)
        static_cast<Router *>(m_device)->removeSubinterface(*iface);
    else if (iface->svi > 0)
        asSwitch(m_device)->removeVlanInterface(iface->svi);
}
