#include "core/pc.h"

#include "core/topology.h"

namespace sim {

Pc::Pc(Topology &topology, int id, const DeviceModel &model) : Device(topology, id, model), m_ip(*this, kDefaultTtl)
{
    createModelPorts(true, false);
    if (!model.defaultModule.isEmpty())
        setModuleUncabled(model.firstSlot, model.defaultModule); // the network card
    m_dhcp = std::make_unique<DhcpClient>(*this);
    if (model.icon == "server") {
        m_dhcpServer = std::make_unique<DhcpServer>(*this, m_ip);
        m_ip.setUdpHandler(kDhcpServerPort, [this](Interface *in, const Ipv4Packet &packet) { m_dhcpServer->handle(in, packet); });
    }
    m_ip.originate = [this](Ipv4Packet packet) { return sendPacket(std::move(packet)); };
}

Result Pc::setAddress(Ipv4Address address, int prefix)
{
    if (m_dhcpEnabled)
        return Result::fail("The address is assigned by DHCP: switch to a static address first");
    const Result valid = validateHostAddress(address, prefix);
    if (!valid)
        return valid;
    Interface &iface = nic();
    iface.hasAddress = true;
    iface.address = address;
    iface.prefix = prefix;
    m_ip.interfaceDown(iface); // cached neighbours belong to the old addressing
    topology().notifyChanged();
    return Result::success();
}

void Pc::dropAddress()
{
    Interface &iface = nic();
    iface.hasAddress = false;
    iface.address = Ipv4Address();
    iface.prefix = 0;
    m_ip.interfaceDown(iface);
}

void Pc::clearAddress()
{
    dropAddress();
    topology().notifyChanged();
}

void Pc::applyLease(Ipv4Address address, int prefix, std::optional<Ipv4Address> newGateway)
{
    Interface &iface = nic();
    iface.hasAddress = true;
    iface.address = address;
    iface.prefix = prefix;
    m_ip.interfaceDown(iface);
    hasGateway = newGateway.has_value();
    gateway = newGateway.value_or(Ipv4Address());
    // Our own doing: tells the views, but must not make other clients retry.
    topology().notifyQuietly();
}

void Pc::setDhcpEnabled(bool enabled)
{
    if (m_dhcpEnabled == enabled)
        return;
    m_dhcpEnabled = enabled;
    dropAddress();
    hasGateway = false;
    gateway = Ipv4Address();
    if (enabled)
        m_dhcp->start();
    else
        m_dhcp->stop();
    topology().notifyChanged();
}

void Pc::renewDhcp()
{
    if (!m_dhcpEnabled)
        return;
    dropAddress();
    m_dhcp->start();
    topology().notifyQuietly();
}

void Pc::releaseDhcp()
{
    if (m_dhcpEnabled)
        m_dhcp->release();
}

void Pc::leaseEnded()
{
    dropAddress();
    hasGateway = false;
    gateway = Ipv4Address();
    topology().notifyQuietly();
}

void Pc::topologyChanged()
{
    // A client that found no server tries again when the network is changed.
    if (m_dhcpEnabled && m_dhcp->state() == DhcpClient::Failed && nic().isUp())
        m_dhcp->start();
}

Result Pc::setGateway(std::optional<Ipv4Address> newGateway)
{
    if (newGateway) {
        const quint32 firstOctet = newGateway->value() >> 24;
        if (firstOctet == 0 || firstOctet == 127 || firstOctet >= 224)
            return Result::fail("Not a valid gateway address");
    }
    hasGateway = newGateway.has_value();
    gateway = newGateway.value_or(Ipv4Address());
    topology().notifyChanged();
    return Result::success();
}

bool Pc::sendPacket(Ipv4Packet packet)
{
    Interface &iface = nic();
    EthernetFrame frame;
    frame.src = iface.mac;
    if (!iface.hasAddress) {
        frame.payload = packet;
        traceEvent(&iface, TraceAction::Dropped, frame, "no IP address");
        return false;
    }
    if (packet.src.isNull())
        packet.src = iface.address;
    if (m_ip.loopbackIfLocal(packet))
        return true;
    if (iface.network().contains(packet.dst)) {
        m_ip.sendVia(iface, packet.dst, packet);
    } else if (hasGateway) {
        m_ip.sendVia(iface, gateway, packet);
    } else {
        frame.payload = packet;
        traceEvent(&iface, TraceAction::Dropped, frame, "no gateway");
        return false;
    }
    return true;
}

void Pc::receive(Interface &in, const EthernetFrame &frame)
{
    if (frame.vlan) {
        // Usually a computer plugged into a trunk port.
        traceEvent(&in, TraceAction::Dropped, frame, "unexpected VLAN tag");
        return;
    }
    if (!m_ip.handleFrame(in, frame))
        traceEvent(&in, TraceAction::Dropped, frame, "not addressed to this host");
}

void Pc::linkStateChanged(Interface &iface)
{
    if (!iface.isUp()) {
        m_ip.interfaceDown(iface);
        if (m_dhcpEnabled && m_dhcp) { // unplugged: the lease is gone, like on a real computer
            m_dhcp->stop();
            dropAddress();
        }
    } else if (m_dhcpEnabled && m_dhcp && m_dhcp->state() != DhcpClient::Bound) {
        m_dhcp->start();
    }
}

} // namespace sim
