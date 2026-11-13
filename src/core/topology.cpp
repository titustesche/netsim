#include "core/topology.h"

#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/router.h"
#include "core/switch.h"

#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace sim {

Topology::Topology() = default;
Topology::~Topology() = default;

MacAddress Topology::allocateMac()
{
    return MacAddress(0x00D0BA000000ULL + ++m_lastMac);
}

void Topology::notifyChanged()
{
    if (m_notifying)
        return; // a change made while re-associating wireless clients
    m_notifying = true;
    updateWireless();
    m_notifying = false;
    if (onChanged)
        onChanged();
}

void Topology::positionsChanged()
{
    if (m_notifying)
        return;
    m_notifying = true;
    const bool changed = updateWireless();
    m_notifying = false;
    if (changed && onChanged)
        onChanged();
}

bool Topology::updateWireless()
{
    bool changed = false;
    std::vector<AccessPoint *> accessPoints;
    for (const auto &dev : m_devices) {
        if (dev->kind() == DeviceKind::AccessPoint)
            accessPoints.push_back(static_cast<AccessPoint *>(dev.get()));
    }
    for (const auto &dev : m_devices) {
        if (dev->kind() == DeviceKind::AccessPoint)
            continue;
        for (const auto &iface : dev->interfaces()) {
            if (iface->media != PortMedia::Wireless)
                continue;
            AccessPoint *best = nullptr;
            double bestDistance = 0;
            if (iface->adminUp && !iface->ssid.isEmpty()) {
                for (AccessPoint *ap : accessPoints) {
                    const double distance = std::hypot(ap->x - dev->x, ap->y - dev->y);
                    const bool joinable = ap->radioEnabled && ap->ssid == iface->ssid && ap->wirelessKey == iface->wirelessKey
                        && distance <= ap->range
                        && (ap->freeRadioPort() || (iface->link && iface->peer()->device == ap));
                    if (joinable && (!best || distance < bestDistance)) {
                        best = ap;
                        bestDistance = distance;
                    }
                }
            }
            Device *current = iface->link ? iface->peer()->device : nullptr;
            if (current == best)
                continue;
            if (iface->link)
                removeLink(iface->link->id);
            if (best)
                connectPorts(*iface, *best->freeRadioPort(), CableType::Wireless);
            changed = true;
        }
    }
    return changed;
}

static std::unique_ptr<Device> makeDevice(Topology &topology, const DeviceModel &model, int id)
{
    switch (model.kind) {
    case DeviceKind::Pc: return std::make_unique<Pc>(topology, id, model);
    case DeviceKind::Switch: return std::make_unique<Switch>(topology, id, model);
    case DeviceKind::Hub: return std::make_unique<Hub>(topology, id, model);
    case DeviceKind::Router: return std::make_unique<Router>(topology, id, model);
    case DeviceKind::MultilayerSwitch: return std::make_unique<MultilayerSwitch>(topology, id, model);
    case DeviceKind::AccessPoint: return std::make_unique<AccessPoint>(topology, id, model);
    }
    return nullptr;
}

Device *Topology::addDevice(DeviceKind kind, double x, double y)
{
    return addDevice(*defaultModel(kind), x, y);
}

Device *Topology::addDevice(const DeviceModel &model, double x, double y)
{
    Device *dev = addDeviceWithId(model, m_lastDeviceId + 1);
    dev->x = x;
    dev->y = y;
    for (int n = 1;; ++n) {
        const QString candidate = model.hostnamePrefix + QString::number(n);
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

Device *Topology::addDeviceWithId(const DeviceModel &model, int id)
{
    if (id <= 0 || device(id))
        return nullptr;
    m_devices.push_back(makeDevice(*this, model, id));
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
    // Hold back notifications until the device is gone: otherwise unplugging its
    // wireless links would immediately re-associate them with the device being removed.
    const bool outer = m_notifying;
    m_notifying = true;
    for (int linkId : linkIds)
        removeLink(linkId);
    m_sim.cancelOwner(dev->owner());
    m_devices.erase(std::find_if(m_devices.begin(), m_devices.end(),
                                 [&](const auto &d) { return d.get() == dev; }));
    m_notifying = outer;
    notifyChanged();
}

Result Topology::connect(Interface &a, Interface &b, std::optional<CableType> type)
{
    if (a.device == b.device)
        return Result::fail("Cannot connect a device to itself");
    if (a.link || b.link)
        return Result::fail("Interface already connected");
    if (a.media == PortMedia::Wireless || b.media == PortMedia::Wireless)
        return Result::fail("Wireless ports connect by themselves: set the same SSID on the computer and the access point");
    if (!type) {
        type = autoCable(a, b);
        if (!type) {
            return Result::fail(QString("No cable fits both ports: %1 is a %2 port, %3 is a %4 port")
                                    .arg(a.name, portMediaName(a.media), b.name, portMediaName(b.media)));
        }
    }
    for (const Interface *end : {&a, &b}) {
        if (end->media != cableMedia(*type)) {
            return Result::fail(QString("A %1 cable does not fit %2 (a %3 port)")
                                    .arg(cableTypeDisplayName(*type), end->name, portMediaName(end->media)));
        }
    }
    return connectPorts(a, b, *type);
}

Result Topology::connectPorts(Interface &a, Interface &b, CableType type)
{
    auto link = std::make_unique<Link>();
    link->id = ++m_lastLinkId;
    link->a = &a;
    link->b = &b;
    link->type = type;
    link->owner = m_sim.newOwner();
    a.link = link.get();
    b.link = link.get();
    m_links.push_back(std::move(link));
    a.device->linkStateChanged(a);
    b.device->linkStateChanged(b);
    notifyChanged();
    return Result::success();
}

Result Topology::setLinkCable(int id, std::optional<CableType> type)
{
    Link *l = link(id);
    if (!l)
        return Result::fail("Unknown cable");
    if (!type)
        type = autoCable(*l->a, *l->b);
    if (l->type == CableType::Wireless || !type || cableMedia(*type) != l->a->media || cableMedia(*type) != l->b->media)
        return Result::fail("That cable does not fit these ports");
    if (l->type == *type)
        return Result::success();
    l->type = *type;
    m_sim.cancelOwner(l->owner); // frames on the old cable are lost
    l->a->inFlight = 0;
    l->b->inFlight = 0;
    l->a->device->linkStateChanged(*l->a);
    l->b->device->linkStateChanged(*l->b);
    notifyChanged();
    return Result::success();
}

std::optional<std::pair<Interface *, Interface *>> Topology::freePortPair(const Device &a, const Device &b,
                                                                          std::optional<CableType> type,
                                                                          QString *error) const
{
    bool aHasFree = false, bHasFree = false;
    for (const auto &pa : a.interfaces()) {
        if (pa->link || pa->media == PortMedia::Wireless || (type && pa->media != cableMedia(*type)))
            continue;
        aHasFree = true;
        for (const auto &pb : b.interfaces()) {
            if (pb->link || pb->media == PortMedia::Wireless || (type && pb->media != cableMedia(*type)))
                continue;
            bHasFree = true;
            if (pa->media == pb->media)
                return std::make_pair(pa.get(), pb.get());
        }
    }
    if (error) {
        const QString what = type ? portMediaName(cableMedia(*type)) + " " : QString();
        if (!aHasFree)
            *error = QString("%1 has no free %2port").arg(a.hostname, what);
        else if (!bHasFree)
            *error = QString("%1 has no free %2port").arg(b.hostname, what);
        else
            *error = QString("%1 and %2 have no free ports of the same kind").arg(a.hostname, b.hostname);
    }
    return std::nullopt;
}

Result Topology::setModule(Device &device, int slot, const QString &moduleId)
{
    if (device.moduleInSlot(slot) == moduleId && !moduleId.isEmpty())
        return Result::success();
    if (!moduleId.isEmpty()) {
        const ModuleSpec *module = findModule(moduleId);
        if (!module || module->slotType != device.model().slotType || device.model().slotCount == 0
            || slot < device.model().firstSlot || slot >= device.model().firstSlot + device.model().slotCount)
            return Result::fail(QString("Module %1 does not fit slot %2 of a %3")
                                    .arg(moduleId).arg(slot).arg(device.model().displayName));
    }
    std::vector<int> linkIds;
    for (const auto &iface : device.interfaces()) {
        if (iface->slot == slot && iface->link)
            linkIds.push_back(iface->link->id);
    }
    // One notification, after the ports exist again. Until then nothing may re-associate
    // a wireless card that is about to be pulled out.
    const bool outer = m_notifying;
    m_notifying = true;
    for (int linkId : linkIds)
        removeLink(linkId);
    const Result result = device.setModuleUncabled(slot, moduleId);
    m_notifying = outer;
    notifyChanged();
    return result;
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
        if (!peer->isBridging()) {
            if (peer != &start && std::find(result.begin(), result.end(), peer) == result.end())
                result.push_back(peer);
            continue;
        }
        if (visitedSwitches.contains(peer->device))
            continue;
        visitedSwitches.insert(peer->device);
        for (const auto &port : peer->device->interfaces()) {
            if (port.get() != peer && port->isBridging())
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
            if (iface->media == PortMedia::Wireless && dev->kind() != DeviceKind::AccessPoint && iface->adminUp && !iface->link) {
                out.push_back({dev->id(), iface->ssid.isEmpty()
                                              ? QString("The wireless card has no SSID: enter the network name of an access point")
                                              : QString("No access point offering \"%1\" is in range (or the key differs)").arg(iface->ssid)});
            }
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
                    routerPresent = routerPresent || other->device->kind() != DeviceKind::Pc;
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
                        if (other->device->kind() != DeviceKind::Pc && other->hasAddress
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

    for (const auto &dev : m_devices) {
        if (dev->kind() != DeviceKind::MultilayerSwitch)
            continue;
        const auto *mls = static_cast<const MultilayerSwitch *>(dev.get());
        const bool hasRoutedAddress = std::any_of(dev->interfaces().begin(), dev->interfaces().end(),
                                                  [](const auto &i) { return i->hasAddress; });
        if (hasRoutedAddress && !mls->ipRouting)
            out.push_back({dev->id(), "IP routing is disabled: routed ports will not forward between networks"});
    }

    for (const auto &l : m_links) {
        const Interface *a = l->a;
        const Interface *b = l->b;
        if (!l->compatible()) {
            const auto needed = autoCable(*a, *b);
            out.push_back({a->device->id(),
                           QString("Wrong cable between %1 and %2 %3: this needs a %4 cable, not %5")
                               .arg(a->name, b->device->hostname, b->name,
                                    needed ? cableTypeDisplayName(*needed) : QString("different"),
                                    cableTypeDisplayName(l->type))});
        }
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
        if (!l->a->isBridging() || !l->b->isBridging())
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
