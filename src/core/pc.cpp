#include "core/pc.h"

#include "core/topology.h"

namespace sim {

Pc::Pc(Topology &topology, int id, const DeviceModel &model) : Device(topology, id, model), m_ip(*this, kDefaultTtl)
{
    createModelPorts(true, false);
    if (!model.defaultModule.isEmpty())
        setModuleUncabled(model.firstSlot, model.defaultModule); // the network card
    m_ip.originate = [this](Ipv4Packet packet) { return sendPacket(std::move(packet)); };
}

Result Pc::setAddress(Ipv4Address address, int prefix)
{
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

void Pc::clearAddress()
{
    Interface &iface = nic();
    iface.hasAddress = false;
    iface.address = Ipv4Address();
    iface.prefix = 0;
    m_ip.interfaceDown(iface);
    topology().notifyChanged();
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
    if (!iface.isUp())
        m_ip.interfaceDown(iface);
}

} // namespace sim
