#include "core/multilayerswitch.h"

#include "core/topology.h"

namespace sim {

MultilayerSwitch::MultilayerSwitch(Topology &topology, int id, const DeviceModel &model)
    : Router(topology, id, model), m_bridge(*this, this)
{
    createModelPorts(true, true, true);
    ipRouting = false;
    m_vlans.insert(1, "default");
}

// ---- VLAN database ----

Result MultilayerSwitch::createVlan(int id, const QString &name)
{
    if (!validVlanId(id))
        return Result::fail("VLAN numbers range from 1 to 4094");
    const QString label = name.trimmed();
    if (m_vlans.contains(id) && (label.isEmpty() || m_vlans.value(id) == label))
        return Result::success();
    m_vlans.insert(id, label.isEmpty() ? (id == 1 ? QString("default") : QString("VLAN%1").arg(id, 4, 10, QChar('0'))) : label);
    topology().notifyChanged();
    return Result::success();
}

Result MultilayerSwitch::removeVlan(int id)
{
    if (id == 1)
        return Result::fail("The default VLAN 1 cannot be removed");
    if (!m_vlans.contains(id))
        return Result::fail(QString("VLAN %1 does not exist").arg(id));
    // Ports stay assigned to the VLAN, as on real hardware: they are inactive until it is recreated.
    m_vlans.remove(id);
    m_bridge.forgetVlan(id);
    topology().notifyChanged();
    return Result::success();
}

// ---- switchports ----

Result MultilayerSwitch::setAccessVlan(Interface &port, int vlan)
{
    if (!validVlanId(vlan))
        return Result::fail("VLAN numbers range from 1 to 4094");
    if (!port.switchport)
        return Result::fail("This is a routed port, not a switchport");
    if (!m_vlans.contains(vlan))
        m_vlans.insert(vlan, QString("VLAN%1").arg(vlan, 4, 10, QChar('0')));
    if (port.accessVlan != vlan) {
        port.accessVlan = vlan;
        m_bridge.forget(port);
    }
    topology().notifyChanged();
    return Result::success();
}

void MultilayerSwitch::setTrunk(Interface &port, bool trunk)
{
    const SwitchportMode mode = trunk ? SwitchportMode::Trunk : SwitchportMode::Access;
    if (port.mode == mode)
        return;
    port.mode = mode;
    m_bridge.forget(port);
    topology().notifyChanged();
}

Result MultilayerSwitch::setNativeVlan(Interface &port, int vlan)
{
    if (!validVlanId(vlan))
        return Result::fail("VLAN numbers range from 1 to 4094");
    port.nativeVlan = vlan;
    m_bridge.forget(port);
    topology().notifyChanged();
    return Result::success();
}

void MultilayerSwitch::setAllowedVlans(Interface &port, const QSet<int> &vlans)
{
    port.allowedVlans = vlans;
    m_bridge.forget(port);
    topology().notifyChanged();
}

Result MultilayerSwitch::setSwitchport(Interface &port, bool switchport)
{
    if (port.isVirtual())
        return Result::fail("Not a physical port");
    if (port.switchport == switchport)
        return Result::success();
    if (!switchport && !isLayer3())
        return Result::fail("A layer 2 switch has no routed ports");
    if (switchport)
        clearInterfaceAddress(port); // also forgets its ARP entries
    m_bridge.forget(port);
    port.switchport = switchport;
    topology().notifyChanged();
    return Result::success();
}

Result MultilayerSwitch::setIpRouting(bool enabled)
{
    if (enabled && !isLayer3())
        return Result::fail("A layer 2 switch cannot route");
    if (ipRouting != enabled) {
        ipRouting = enabled;
        topology().notifyChanged();
    }
    return Result::success();
}

// ---- VLAN interfaces ----

Interface *MultilayerSwitch::vlanInterfaceFor(int vlan) const
{
    for (const auto &iface : interfaces()) {
        if (iface->svi == vlan)
            return iface.get();
    }
    return nullptr;
}

Result MultilayerSwitch::createVlanInterface(int vlan, Interface **created)
{
    if (!validVlanId(vlan))
        return Result::fail("VLAN numbers range from 1 to 4094");
    Interface *existing = vlanInterfaceFor(vlan);
    if (!existing) {
        auto iface = std::make_unique<Interface>();
        iface->name = QString("Vlan%1").arg(vlan);
        iface->svi = vlan;
        iface->mac = topology().allocateMac();
        iface->adminUp = vlan != 1;
        // Keep VLAN interfaces after the physical ports, ordered by VLAN.
        const Interface *after = interfaces().empty() ? nullptr : interfaces().back().get();
        for (const auto &other : interfaces()) {
            if (other->svi > vlan) {
                after = nullptr;
                for (const auto &candidate : interfaces()) {
                    if (candidate.get() == other.get())
                        break;
                    after = candidate.get();
                }
                break;
            }
        }
        existing = &insertInterface(std::move(iface), after);
        topology().notifyChanged();
    }
    if (created)
        *created = existing;
    return Result::success();
}

void MultilayerSwitch::removeVlanInterface(int vlan)
{
    if (Interface *iface = vlanInterfaceFor(vlan)) {
        removeInterface(*iface);
        topology().notifyChanged();
    }
}

bool MultilayerSwitch::vlanInterfaceUp(const Interface &iface) const
{
    // Up while the VLAN exists and at least one port carrying it is up.
    if (!m_vlans.contains(iface.svi))
        return false;
    for (const auto &port : interfaces()) {
        if (port->isBridging() && port->switchport && port->carriesVlan(iface.svi) && port->isUp())
            return true;
    }
    return false;
}

Interface *MultilayerSwitch::vlanInterface(int vlan) const
{
    Interface *iface = vlanInterfaceFor(vlan);
    return iface && iface->isUp() ? iface : nullptr;
}

void MultilayerSwitch::vlanInterfaceReceive(Interface &iface, const EthernetFrame &frame)
{
    Router::receive(iface, frame);
}

void MultilayerSwitch::sendFromVlanInterface(Interface &iface, const EthernetFrame &frame, TraceAction action)
{
    m_bridge.originate(iface.svi, frame, action);
}

void MultilayerSwitch::receive(Interface &in, const EthernetFrame &frame)
{
    if (in.switchport)
        m_bridge.receive(in, frame);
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
