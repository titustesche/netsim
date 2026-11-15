#include "core/router.h"

#include "core/topology.h"

#include <algorithm>

namespace sim {

Router::Router(Topology &topology, int id, const DeviceModel &model)
    : Device(topology, id, model), m_ip(*this, kDefaultTtl), m_dhcp(*this, m_ip)
{
    m_ip.setUdpHandler(kDhcpServerPort, [this](Interface *in, const Ipv4Packet &packet) { handleDhcp(in, packet); });
    if (model.kind == DeviceKind::Router)
        createModelPorts(false, false);
    m_ip.originate = [this](Ipv4Packet packet) { return sendPacket(std::move(packet)); };
}

Result Router::setInterfaceAddress(Interface &iface, Ipv4Address address, int prefix)
{
    if (iface.switchport)
        return Result::fail("IP addresses may not be configured on L2 links");
    if (iface.parent && iface.dot1q == 0)
        return Result::fail("Configure the VLAN of this subinterface first (encapsulation dot1Q)");
    const Result valid = validateHostAddress(address, prefix);
    if (!valid)
        return valid;
    const Ipv4Network network(address, prefix);
    for (const auto &other : interfaces()) {
        if (other.get() != &iface && other->hasAddress && other->network().overlaps(network))
            return Result::fail(QString("%1 overlaps with %2").arg(network.toString(), other->name));
    }
    iface.hasAddress = true;
    iface.address = address;
    iface.prefix = prefix;
    m_ip.interfaceDown(iface);
    topology().notifyChanged();
    return Result::success();
}

void Router::clearInterfaceAddress(Interface &iface)
{
    iface.hasAddress = false;
    iface.address = Ipv4Address();
    iface.prefix = 0;
    m_ip.interfaceDown(iface);
    topology().notifyChanged();
}

Result Router::addStaticRoute(Ipv4Network network, Ipv4Address nextHop)
{
    if (nextHop.isNull())
        return Result::fail("Invalid next hop address");
    for (const Route &route : m_static) {
        if (route.network == network && route.nextHop == nextHop)
            return Result::success();
    }
    Route route;
    route.network = network;
    route.nextHop = nextHop;
    m_static.push_back(route);
    topology().notifyChanged();
    return Result::success();
}

bool Router::removeStaticRoute(Ipv4Network network, Ipv4Address nextHop)
{
    const auto it = std::find_if(m_static.begin(), m_static.end(), [&](const Route &r) {
        return r.network == network && r.nextHop == nextHop;
    });
    if (it == m_static.end())
        return false;
    m_static.erase(it);
    topology().notifyChanged();
    return true;
}

std::vector<Route> Router::routingTable() const
{
    std::vector<Route> table;
    for (const auto &iface : interfaces()) {
        if (iface->hasAddress && iface->isUp()) {
            Route route;
            route.network = iface->network();
            route.iface = iface.get();
            route.connected = true;
            table.push_back(route);
        }
    }
    const size_t connectedCount = table.size();
    for (Route route : m_static) {
        for (size_t i = 0; i < connectedCount; ++i) {
            // A next hop that is one of our own addresses would loop the packet back to us.
            if (table[i].network.contains(route.nextHop) && !m_ip.isLocalAddress(route.nextHop)) {
                route.iface = table[i].iface;
                table.push_back(route);
                break;
            }
        }
    }
    std::stable_sort(table.begin(), table.end(), [](const Route &a, const Route &b) {
        if (a.network.address() != b.network.address())
            return a.network.address() < b.network.address();
        return a.network.prefix() < b.network.prefix();
    });
    return table;
}

std::optional<Route> Router::lookup(Ipv4Address destination) const
{
    std::optional<Route> best;
    for (const Route &route : routingTable()) {
        if (!route.network.contains(destination))
            continue;
        const bool better = !best || route.network.prefix() > best->network.prefix()
            || (route.network.prefix() == best->network.prefix() && route.connected && !best->connected);
        if (better)
            best = route;
    }
    return best;
}

bool Router::sendPacket(Ipv4Packet packet)
{
    if (m_ip.loopbackIfLocal(packet))
        return true;
    const std::optional<Route> route = lookup(packet.dst);
    if (!route) {
        EthernetFrame frame;
        frame.payload = packet;
        traceEvent(nullptr, TraceAction::Dropped, frame, "no route to host");
        return false;
    }
    if (packet.src.isNull())
        packet.src = route->iface->address;
    m_ip.sendVia(*route->iface, route->connected ? packet.dst : route->nextHop, packet);
    return true;
}

void Router::sendIcmpError(Interface &in, const Ipv4Packet &offending, IcmpMessage::Type type)
{
    if (offending.icmp.isError() || !in.hasAddress)
        return; // never answer an error with an error
    Ipv4Packet error;
    error.src = in.address;
    error.dst = offending.src;
    error.ttl = kDefaultTtl;
    error.id = m_ip.nextPacketId();
    error.icmp.type = type;
    error.icmp.origSrc = offending.src;
    error.icmp.origDst = offending.dst;
    error.icmp.origId = offending.icmp.id;
    error.icmp.origSequence = offending.icmp.sequence;
    sendPacket(error);
}

void Router::forward(Interface &in, const EthernetFrame &frame, Ipv4Packet packet)
{
    if (!ipRouting) {
        traceEvent(&in, TraceAction::Dropped, frame, "IP routing disabled");
        return;
    }
    if (packet.ttl <= 1) {
        traceEvent(&in, TraceAction::Dropped, frame, "TTL expired");
        sendIcmpError(in, packet, IcmpMessage::TimeExceeded);
        return;
    }
    const std::optional<Route> route = lookup(packet.dst);
    if (!route) {
        traceEvent(&in, TraceAction::Dropped, frame, "no route to host");
        sendIcmpError(in, packet, IcmpMessage::DestinationUnreachable);
        return;
    }
    traceEvent(&in, TraceAction::Received, frame);
    packet.ttl -= 1;
    m_ip.sendVia(*route->iface, route->connected ? packet.dst : route->nextHop, packet, TraceAction::Forwarded);
}

void Router::setHelperAddress(Interface &iface, std::optional<Ipv4Address> server)
{
    iface.hasHelper = server.has_value();
    iface.helperAddress = server.value_or(Ipv4Address());
    topology().notifyChanged();
}

// Port 67: we may be the server, or a relay agent between a client network and a server.
void Router::handleDhcp(Interface *in, const Ipv4Packet &packet)
{
    if (!packet.dhcp)
        return;
    const DhcpMessage &message = *packet.dhcp;

    if (!message.fromClient()) {
        // A server's answer to a request we relayed: broadcast it on the client's network.
        for (const auto &iface : interfaces()) {
            if (iface->hasAddress && iface->address == message.relayAddress) {
                Ipv4Packet down = packet;
                down.src = iface->address;
                down.dst = Ipv4Address(0xFFFFFFFFu);
                down.dstPort = kDhcpClientPort;
                down.ttl = kDefaultTtl;
                m_ip.sendBroadcast(*iface, down);
                return;
            }
        }
        return;
    }
    if (in && in->hasHelper && in->hasAddress && packet.isLimitedBroadcast()) {
        // Relay the client's broadcast to the configured server, noting which network it came from.
        Ipv4Packet up = packet;
        if (up.dhcp->relayAddress.isNull())
            up.dhcp->relayAddress = in->address;
        up.src = in->address;
        up.dst = in->helperAddress;
        up.ttl = kDefaultTtl;
        sendPacket(up);
        return;
    }
    m_dhcp.handle(in, packet);
}

Result Router::addSubinterface(Interface &parent, int number, Interface **created)
{
    if (parent.media == PortMedia::Other)
        return Result::fail(QString("%1 is not simulated yet").arg(parent.name));
    if (parent.isVirtual() || parent.switchport)
        return Result::fail("Subinterfaces belong to a routed physical port");
    if (number < 1 || number > 4094)
        return Result::fail("Subinterface numbers range from 1 to 4094");
    const QString name = QString("%1.%2").arg(parent.name).arg(number);
    Interface *existing = interface(name);
    if (!existing) {
        auto sub = std::make_unique<Interface>();
        sub->name = name;
        sub->parent = &parent;
        sub->mac = parent.mac;
        sub->media = parent.media;
        sub->slot = parent.slot;
        sub->adminUp = true;
        // After the parent and its existing subinterfaces.
        const Interface *after = &parent;
        for (const auto &iface : interfaces()) {
            if (iface->parent == &parent)
                after = iface.get();
        }
        existing = &insertInterface(std::move(sub), after);
        topology().notifyChanged();
    }
    if (created)
        *created = existing;
    return Result::success();
}

void Router::removeSubinterface(Interface &subinterface)
{
    if (!subinterface.parent)
        return;
    removeInterface(subinterface);
    topology().notifyChanged();
}

Result Router::setEncapsulation(Interface &subinterface, int vlan, bool native)
{
    if (!subinterface.parent)
        return Result::fail("Only subinterfaces carry a VLAN tag");
    if (vlan < 1 || vlan > 4094)
        return Result::fail("VLAN numbers range from 1 to 4094");
    for (const auto &other : interfaces()) {
        if (other.get() != &subinterface && other->parent == subinterface.parent && other->dot1q == vlan)
            return Result::fail(QString("VLAN %1 is already used by %2").arg(vlan).arg(other->name));
    }
    subinterface.dot1q = vlan;
    subinterface.dot1qNative = native;
    m_ip.interfaceDown(subinterface);
    topology().notifyChanged();
    return Result::success();
}

Interface *Router::subinterfaceFor(const Interface &parent, std::optional<quint16> tag) const
{
    for (const auto &iface : interfaces()) {
        if (iface->parent != &parent || iface->dot1q == 0)
            continue;
        if (tag ? (!iface->dot1qNative && iface->dot1q == int(*tag)) : iface->dot1qNative)
            return iface.get();
    }
    return nullptr;
}

void Router::receive(Interface &port, const EthernetFrame &tagged)
{
    // A tagged frame belongs to the subinterface of that VLAN; an untagged one to the
    // native subinterface if there is one, else to the port itself.
    Interface *in = &port;
    if (!port.isVirtual()) {
        Interface *sub = subinterfaceFor(port, tagged.vlan);
        if (sub) {
            in = sub;
        } else if (tagged.vlan) {
            traceEvent(&port, TraceAction::Dropped, tagged, QString("no subinterface for VLAN %1").arg(*tagged.vlan));
            return;
        }
    }
    EthernetFrame frame = tagged;
    frame.vlan.reset();
    if (!in->adminUp) {
        traceEvent(in, TraceAction::Dropped, frame, "interface down");
        return;
    }
    if (!in->hasAddress) {
        traceEvent(in, TraceAction::Dropped, frame, "no IP address on interface");
        return;
    }
    if (!m_ip.handleFrame(*in, frame))
        forward(*in, frame, *frame.ip());
}

void Router::linkStateChanged(Interface &iface)
{
    if (iface.isUp())
        return;
    m_ip.interfaceDown(iface);
    for (const auto &sub : interfaces()) {
        if (sub->parent == &iface)
            m_ip.interfaceDown(*sub);
    }
}

} // namespace sim
