#include "core/device.h"

#include "core/topology.h"

namespace sim {

Interface *Interface::peer() const
{
    if (!link)
        return nullptr;
    return link->a == this ? link->b : link->a;
}

bool Interface::isUp() const
{
    const Interface *other = peer();
    return adminUp && other && other->adminUp;
}

QString Interface::shortName() const
{
    QString n = name;
    n.replace("GigabitEthernet", "Gi");
    n.replace("FastEthernet", "Fa");
    return n;
}

Device::Device(Topology &topology, int id, DeviceKind kind)
    : m_topology(topology), m_id(id), m_kind(kind), m_owner(topology.sim().newOwner())
{
}

Device::~Device() = default;

Simulator &Device::sim() const
{
    return m_topology.sim();
}

Interface *Device::interface(const QString &name) const
{
    for (const auto &iface : m_interfaces) {
        if (iface->name.compare(name, Qt::CaseInsensitive) == 0)
            return iface.get();
    }
    return nullptr;
}

Interface *Device::firstFreeInterface() const
{
    for (const auto &iface : m_interfaces) {
        if (!iface->link)
            return iface.get();
    }
    return nullptr;
}

Interface &Device::addInterface(const QString &name, bool adminUp)
{
    auto iface = std::make_unique<Interface>();
    iface->name = name;
    iface->adminUp = adminUp;
    iface->mac = m_topology.allocateMac();
    iface->device = this;
    m_interfaces.push_back(std::move(iface));
    return *m_interfaces.back();
}

void Device::traceEvent(Interface *iface, TraceAction action, const EthernetFrame &frame,
                        const QString &reason, int linkId)
{
    TraceEntry entry;
    entry.deviceId = m_id;
    entry.interfaceName = iface ? iface->name : QString();
    entry.action = action;
    entry.frame = frame;
    entry.reason = reason;
    entry.linkId = linkId;
    sim().trace(std::move(entry));
}

void Device::send(Interface &out, const EthernetFrame &frame, TraceAction action)
{
    if (!out.isUp()) {
        traceEvent(&out, TraceAction::Dropped, frame, "interface down");
        return;
    }
    if (out.inFlight >= kMaxFramesInFlight) {
        traceEvent(&out, TraceAction::Dropped, frame, "link congested");
        return;
    }
    traceEvent(&out, action, frame, {}, out.link->id);
    ++out.inFlight;
    Interface *peer = out.peer();
    Interface *self = &out;
    // Scheduled under the cable's owner: unplugging the cable cancels the delivery,
    // and removing a device removes its cables first, so `peer` is alive when this runs.
    sim().schedule(kLinkDelay, out.link->owner, [self, peer, frame] {
        --self->inFlight;
        if (peer->isUp())
            peer->device->receive(*peer, frame);
    });
}

void Device::setAdminUp(Interface &iface, bool up)
{
    if (iface.adminUp == up)
        return;
    iface.adminUp = up;
    linkStateChanged(iface);
    if (Interface *peer = iface.peer())
        peer->device->linkStateChanged(*peer);
    m_topology.notifyChanged();
}

} // namespace sim
