#include "core/multilayerswitch.h"

#include "core/topology.h"

namespace sim {

MultilayerSwitch::MultilayerSwitch(Topology &topology, int id, const DeviceModel &model)
    : Router(topology, id, model), m_bridge(*this)
{
    createModelPorts(true, true, true);
    ipRouting = false;
}

void MultilayerSwitch::setSwitchport(Interface &iface, bool switchport)
{
    if (iface.switchport == switchport)
        return;
    if (switchport)
        clearInterfaceAddress(iface); // also forgets its ARP entries
    m_bridge.forget(iface);
    iface.switchport = switchport;
    topology().notifyChanged();
}

void MultilayerSwitch::setIpRouting(bool enabled)
{
    if (ipRouting == enabled)
        return;
    ipRouting = enabled;
    topology().notifyChanged();
}

void MultilayerSwitch::receive(Interface &in, const EthernetFrame &frame)
{
    if (in.switchport)
        m_bridge.receive(in, frame, [](const Interface &port) { return port.switchport; });
    else
        Router::receive(in, frame);
}

void MultilayerSwitch::linkStateChanged(Interface &iface)
{
    if (!iface.isUp())
        m_bridge.forget(iface);
    Router::linkStateChanged(iface);
}

void MultilayerSwitch::interfaceRemoved(Interface &iface)
{
    m_bridge.forget(iface);
    Router::interfaceRemoved(iface);
}

} // namespace sim
