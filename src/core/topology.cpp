#include "core/topology.h"

#include "core/pc.h"
#include "core/router.h"
#include "core/switch.h"

#include <QHash>
#include <QSet>
#include <algorithm>

namespace sim {

Topology::Topology() = default;
Topology::~Topology() = default;

MacAddress Topology::allocateMac()
{
    return MacAddress(0x00D0BA000000ULL + ++m_lastMac);
}

void Topology::notifyChanged()
{
    if (onChanged)
        onChanged();
}

static QString hostnamePrefix(DeviceKind kind)
{
    switch (kind) {
    case DeviceKind::Pc: return "PC";
    case DeviceKind::Switch: return "Switch";
    case DeviceKind::Router: return "Router";
    }
    return {};
}

static std::unique_ptr<Device> makeDevice(Topology &topology, DeviceKind kind, int id)
{
    switch (kind) {
    case DeviceKind::Pc: return std::make_unique<Pc>(topology, id);
    case DeviceKind::Switch: return std::make_unique<Switch>(topology, id);
    case DeviceKind::Router: return std::make_unique<Router>(topology, id);
    }
    return nullptr;
}

Device *Topology::addDevice(DeviceKind kind, double x, double y)
{
    Device *dev = addDeviceWithId(kind, m_lastDeviceId + 1);
    dev->x = x;
    dev->y = y;
    const QString prefix = hostnamePrefix(kind);
    for (int n = 1;; ++n) {
        const QString candidate = prefix + QString::number(n);
        const bool taken = std::any_of(m_devices.begin(), m_devices.end(),
                                       [&](const auto &d) { return d->hostname == candidate; });
        if (!taken) {
            dev->hostname = candidate;
            break;
        }
    }
    notifyChanged();
    return dev;
}

Device *Topology::addDeviceWithId(DeviceKind kind, int id)
{
    if (id <= 0 || device(id))
        return nullptr;
    m_devices.push_back(makeDevice(*this, kind, id));
    m_lastDeviceId = qMax(m_lastDeviceId, id);
    return m_devices.back().get();
}

Device *Topology::device(int id) const
{
    for (const auto &dev : m_devices) {
        if (dev->id() == id)
            return dev.get();
    }
    return nullptr;
}

void Topology::removeDevice(int id)
{
    Device *dev = device(id);
    if (!dev)
        return;
    std::vector<int> linkIds;
    for (const auto &iface : dev->interfaces()) {
        if (iface->link)
            linkIds.push_back(iface->link->id);
    }
    for (int linkId : linkIds)
        removeLink(linkId);
    m_sim.cancelOwner(dev->owner());
    m_devices.erase(std::find_if(m_devices.begin(), m_devices.end(),
                                 [&](const auto &d) { return d.get() == dev; }));
    notifyChanged();
}

Result Topology::connect(Interface &a, Interface &b)
{
    if (a.device == b.device)
        return Result::fail("Cannot connect a device to itself");
    if (a.link || b.link)
        return Result::fail("Interface already connected");
    auto link = std::make_unique<Link>();
    link->id = ++m_lastLinkId;
    link->a = &a;
    link->b = &b;
    link->owner = m_sim.newOwner();
    a.link = link.get();
    b.link = link.get();
    m_links.push_back(std::move(link));
    a.device->linkStateChanged(a);
    b.device->linkStateChanged(b);
    notifyChanged();
    return Result::success();
}

void Topology::removeLink(int id)
{
    auto it = std::find_if(m_links.begin(), m_links.end(), [&](const auto &l) { return l->id == id; });
    if (it == m_links.end())
        return;
    Interface *a = (*it)->a;
    Interface *b = (*it)->b;
    m_sim.cancelOwner((*it)->owner);
    a->link = nullptr;
    b->link = nullptr;
    a->inFlight = 0; // their deliveries were just cancelled
    b->inFlight = 0;
    m_links.erase(it);
    a->device->linkStateChanged(*a);
    b->device->linkStateChanged(*b);
    notifyChanged();
}

Link *Topology::link(int id) const
{
    for (const auto &l : m_links) {
        if (l->id == id)
            return l.get();
    }
    return nullptr;
}

void Topology::clear()
{
    for (const auto &l : m_links)
        m_sim.cancelOwner(l->owner);
    for (const auto &d : m_devices)
        m_sim.cancelOwner(d->owner());
    m_links.clear();
    m_devices.clear();
    m_lastDeviceId = 0;
    m_lastLinkId = 0;
    m_lastMac = 0;
    m_sim.clearTrace();
    notifyChanged();
}

std::vector<Interface *> Topology::broadcastDomain(const Interface &start) const
{
    std::vector<Interface *> result;
    QSet<const Device *> visitedSwitches;
    std::vector<const Interface *> frontier{&start};
    while (!frontier.empty()) {
        const Interface *iface = frontier.back();
        frontier.pop_back();
        Interface *peer = iface->peer();
        if (!peer)
            continue;
        if (peer->device->kind() != DeviceKind::Switch) {
            if (peer != &start && std::find(result.begin(), result.end(), peer) == result.end())
                result.push_back(peer);
            continue;
        }
        if (visitedSwitches.contains(peer->device))
            continue;
        visitedSwitches.insert(peer->device);
        for (const auto &port : peer->device->interfaces()) {
            if (port.get() != peer)
                frontier.push_back(port.get());
        }
    }
    return result;
}

std::vector<Diagnostic> Topology::diagnostics() const
{
    std::vector<Diagnostic> out;

    for (const auto &dev : m_devices) {
        for (const auto &iface : dev->interfaces()) {
            if (iface->link && !iface->adminUp)
                out.push_back({dev->id(), QString("%1 is cabled but administratively down").arg(iface->name)});
            if (!iface->hasAddress)
                continue;
            for (Interface *other : broadcastDomain(*iface)) {
                if (other->hasAddress && other->address == iface->address) {
                    out.push_back({dev->id(), QString("Duplicate IP address %1 (also on %2)")
                                                  .arg(iface->address.toString(), other->device->hostname)});
                }
            }
        }
        if (dev->kind() == DeviceKind::Pc) {
            const Pc *pc = static_cast<const Pc *>(dev.get());
            const Interface &nic = pc->nic();
            if (nic.hasAddress && !pc->hasGateway && nic.link) {
                // Only worth a hint when there is a router to use: an isolated LAN needs no gateway.
                bool routerPresent = false;
                for (Interface *other : broadcastDomain(nic))
                    routerPresent = routerPresent || other->device->kind() == DeviceKind::Router;
                if (routerPresent) {
                    out.push_back({dev->id(), QString("No default gateway: %1 can only reach its own subnet %2")
                                                  .arg(dev->hostname, nic.network().toString())});
                }
            }
            if (nic.hasAddress && pc->hasGateway) {
                if (!nic.network().contains(pc->gateway)) {
                    out.push_back({dev->id(), QString("Gateway %1 is outside the PC's subnet %2")
                                                  .arg(pc->gateway.toString(), nic.network().toString())});
                } else if (nic.link) {
                    bool found = false;
                    for (Interface *other : broadcastDomain(nic)) {
                        if (other->device->kind() == DeviceKind::Router && other->hasAddress
                            && other->address == pc->gateway)
                            found = true;
                    }
                    if (!found) {
                        out.push_back({dev->id(),
                                       QString("Gateway %1 does not match any connected router interface")
                                           .arg(pc->gateway.toString())});
                    }
                }
            }
        }
    }

    for (const auto &l : m_links) {
        const Interface *a = l->a;
        const Interface *b = l->b;
        if (a->hasAddress && b->hasAddress && a->network() != b->network()) {
            out.push_back({a->device->id(),
                           QString("%1 (%2) and %3 %4 (%5) are in different subnets")
                               .arg(a->name, a->network().toString(), b->device->hostname, b->name,
                                    b->network().toString())});
        }
    }

    // Switching loop: a cycle in the graph formed by switch-to-switch cables (union-find).
    QHash<int, int> parent;
    std::function<int(int)> find = [&](int v) {
        if (!parent.contains(v))
            parent[v] = v;
        return parent[v] == v ? v : parent[v] = find(parent[v]);
    };
    for (const auto &l : m_links) {
        const Device *a = l->a->device;
        const Device *b = l->b->device;
        if (a->kind() != DeviceKind::Switch || b->kind() != DeviceKind::Switch)
            continue;
        const int ra = find(a->id());
        const int rb = find(b->id());
        if (ra == rb) {
            out.push_back({qMin(a->id(), b->id()),
                           QString("Switching loop: %1 and %2 are connected in a ring")
                               .arg(a->hostname, b->hostname)});
            break;
        }
        parent[ra] = rb;
    }
    return out;
}

} // namespace sim
