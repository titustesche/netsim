#include "core/topology.h"

#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/placeholder.h"
#include "core/router.h"
#include "core/switch.h"

#include <QHash>
#include <QPair>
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
    for (const auto &dev : m_devices)
        dev->topologyChanged();
    m_notifying = false;
    if (onChanged)
        onChanged();
}

void Topology::notifyQuietly()
{
    if (m_notifying)
        return;
    if (onRuntimeChanged)
        onRuntimeChanged();
    else if (onChanged)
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
    case DeviceKind::Placeholder: return std::make_unique<PlaceholderDevice>(topology, id);
    }
    return nullptr;
}

Device *Topology::addDevice(DeviceKind kind, double x, double y)
{
    const DeviceModel *model = defaultModel(kind);
    return model ? addDevice(*model, x, y) : nullptr; // a placeholder needs addPlaceholder()
}

Device *Topology::addDevice(const DeviceModel &model, double x, double y)
{
    Device *dev = addDeviceWithId(model, m_lastDeviceId + 1);
    dev->x = x;
    dev->y = y;
    dev->name = unusedName(model.hostnamePrefix);
    dev->hostname = dev->name;
    notifyChanged();
    return dev;
}

// The prefix plus the lowest number no device uses as its name or hostname.
QString Topology::unusedName(const QString &prefix) const
{
    for (int n = 1;; ++n) {
        const QString candidate = prefix + QString::number(n);
        const bool taken = std::any_of(m_devices.begin(), m_devices.end(),
                                       [&](const auto &d) { return d->hostname == candidate || d->name == candidate; });
        if (!taken)
            return candidate;
    }
}

PlaceholderDevice *Topology::addPlaceholder(const QString &ptType, const QString &ptModel, int id)
{
    const bool announce = id == 0;
    auto *dev = static_cast<PlaceholderDevice *>(addDeviceWithId(placeholderModel(), announce ? m_lastDeviceId + 1 : id));
    if (!dev)
        return nullptr;
    dev->ptType = ptType;
    dev->ptModel = ptModel;
    dev->name = unusedName(ptType.isEmpty() ? placeholderModel().hostnamePrefix : ptType);
    dev->hostname = dev->name;
    if (announce)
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

Result Topology::checkEnds(const Interface &a, const Interface &b)
{
    if (a.device == b.device)
        return Result::fail("Cannot connect a device to itself");
    if (a.link || b.link)
        return Result::fail("Interface already connected");
    if (a.isVirtual() || b.isVirtual())
        return Result::fail("Only physical ports can be cabled");
    return Result::success();
}

Result Topology::connectPlaceholder(Interface &a, Interface &b, const QString &ptMedium, const QString &ptCableType)
{
    if (const Result ends = checkEnds(a, b); !ends)
        return ends;
    if (a.media == PortMedia::Wireless || b.media == PortMedia::Wireless)
        return Result::fail("Wireless ports take no cable");
    return connectPorts(a, b, CableType::Placeholder, ptMedium, ptCableType);
}

Result Topology::connect(Interface &a, Interface &b, std::optional<CableType> type)
{
    if (const Result ends = checkEnds(a, b); !ends)
        return ends;
    if (type == CableType::Placeholder)
        return Result::fail("A cable NetSim does not simulate cannot be chosen");
    for (const Interface *end : {&a, &b}) {
        if (end->media == PortMedia::Other)
            return Result::fail(QString("%1 is not simulated yet: no cable NetSim simulates fits it").arg(end->name));
    }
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

Result Topology::connectPorts(Interface &a, Interface &b, CableType type, const QString &ptMedium,
                              const QString &ptCableType)
{
    auto link = std::make_unique<Link>();
    link->id = ++m_lastLinkId;
    link->ptMedium = ptMedium;
    link->ptCableType = ptCableType;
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
    if (l->type == CableType::Placeholder)
        return Result::fail("This cable is not simulated yet: it can only be removed");
    if (type == CableType::Placeholder)
        return Result::fail("That cable does not fit these ports");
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
    const auto usable = [&](const Interface &port) {
        return !port.link && !port.isVirtual() && port.media != PortMedia::Wireless && port.media != PortMedia::Other
            && (!type || port.media == cableMedia(*type));
    };
    for (const auto &pa : a.interfaces()) {
        if (!usable(*pa))
            continue;
        aHasFree = true;
        for (const auto &pb : b.interfaces()) {
            if (!usable(*pb))
                continue;
            bHasFree = true;
            if (pa->media == pb->media)
                return std::make_pair(pa.get(), pb.get());
        }
    }
    if (error) {
        const QString what = type ? portMediaName(cableMedia(*type)) + " " : QString();
        if (!aHasFree)
            *error = QString("%1 has no free %2port").arg(a.name, what);
        else if (!bHasFree)
            *error = QString("%1 has no free %2port").arg(b.name, what);
        else
            *error = QString("%1 and %2 have no free ports of the same kind").arg(a.name, b.name);
    }
    return std::nullopt;
}

Result Topology::setModule(Device &device, int slotIndex, const QString &moduleId)
{
    const DeviceModel &model = device.model();
    if (slotIndex < 0 || slotIndex >= model.slotCount())
        return Result::fail(QString("%1 has no slot %2").arg(model.displayName).arg(slotIndex));
    // A module NetSim keeps but does not simulate can be removed or replaced, as in Packet Tracer
    // (design §7): its kept ports and their cables go with it. Such a slot is empty in modules().
    const bool unsimulated = device.slotContent(slotIndex) != device.moduleInSlot(slotIndex);
    if (device.moduleInSlot(slotIndex) == moduleId && !unsimulated)
        return Result::success();
    if (moduleId.isEmpty() && !device.slotMayBeEmpty(slotIndex))
        return Result::fail("This slot cannot be left empty");
    if (!moduleId.isEmpty()) {
        const ModuleSpec *module = findModule(moduleId);
        if (!module || !moduleFits(model, slotIndex, *module))
            return Result::fail(QString("Module %1 does not fit slot %2 of a %3")
                                    .arg(moduleId, model.moduleSlots[size_t(slotIndex)].label, model.displayName));
    }
    std::vector<int> linkIds;
    for (const auto &iface : device.interfaces()) {
        if (iface->slot == slotIndex && iface->link) // ports NetSim does not simulate included
            linkIds.push_back(iface->link->id);
    }
    // One notification, after the ports exist again. Until then nothing may re-associate
    // a wireless card that is about to be pulled out.
    const bool outer = m_notifying;
    m_notifying = true;
    for (int linkId : linkIds)
        removeLink(linkId);
    const Result result = device.setModuleUncabled(slotIndex, moduleId);
    if (result.ok)
        device.unsimulatedModules.remove(slotIndex);
    // A computer's fresh wireless card starts on DHCP, as in Packet Tracer: its own laptop with
    // this card (missing_devices.pkt "Laptop0") is a DHCP client, and it turned NetSim's static,
    // address-less wireless port into one at stop 4. Files and loaders set the state they hold
    // afterwards.
    if (result.ok && device.kind() == DeviceKind::Pc) {
        auto &pc = static_cast<Pc &>(device);
        const Interface &nic = pc.nic();
        if (nic.slot == slotIndex && nic.media == PortMedia::Wireless && !nic.hasAddress)
            pc.setDhcpEnabled(true);
    }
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
    const auto add = [&](Interface *iface) {
        if (iface && iface != &start && std::find(result.begin(), result.end(), iface) == result.end())
            result.push_back(iface);
    };
    // A frame leaving `out` on its cable, with or without an 802.1Q tag.
    struct Hop {
        const Interface *out;
        std::optional<quint16> tag;
    };
    std::vector<Hop> frontier;
    QSet<QPair<const Device *, int>> visited; // (switch, VLAN); hubs use VLAN -1 - tag

    // Everything a switch does with a frame in `vlan`: its own VLAN interface hears it,
    // and it goes out of every other port carrying the VLAN.
    const auto spread = [&](const Device *sw, int vlan, const Interface *ingress) {
        if (visited.contains({sw, vlan}))
            return;
        visited.insert({sw, vlan});
        for (const auto &port : sw->interfaces()) {
            if (port->svi == vlan)
                add(port.get());
            if (port.get() == ingress || !port->isBridging() || !port->carriesVlan(vlan))
                continue;
            const bool tagged = port->mode == SwitchportMode::Trunk && vlan != port->nativeVlan;
            frontier.push_back({port.get(), tagged ? std::optional<quint16>(quint16(vlan)) : std::nullopt});
        }
    };

    if (start.svi > 0) {
        spread(start.device, start.svi, nullptr);
    } else if (start.parent) {
        frontier.push_back({start.parent, start.dot1qNative ? std::nullopt : std::optional<quint16>(quint16(start.dot1q))});
    } else {
        frontier.push_back({&start, std::nullopt});
    }

    while (!frontier.empty()) {
        const Hop hop = frontier.back();
        frontier.pop_back();
        Interface *peer = hop.out->peer();
        if (!peer || hop.out->link->type == CableType::Placeholder)
            continue; // no frame crosses a placeholder cable
        const Device *dev = peer->device;
        if (dev->kind() == DeviceKind::Hub) {
            const int key = -1 - (hop.tag ? int(*hop.tag) : 0);
            if (visited.contains({dev, key}))
                continue;
            visited.insert({dev, key});
            for (const auto &port : dev->interfaces()) {
                if (port.get() != peer)
                    frontier.push_back({port.get(), hop.tag}); // a hub repeats the frame as it is
            }
        } else if (peer->isBridging()) {
            if (const auto vlan = Bridge::classify(*peer, hop.tag))
                spread(dev, *vlan, peer);
        } else if (const Router *router = dynamic_cast<const Router *>(dev)) {
            Interface *sub = router->subinterfaceFor(*peer, hop.tag);
            if (sub)
                add(sub);
            else if (!hop.tag)
                add(peer);
        } else if (!hop.tag) {
            add(peer);
        }
    }
    return result;
}

// A cable frames cross: not a placeholder cable, which NetSim keeps but does not simulate.
static bool simulatedLink(const Interface &iface)
{
    return iface.link && iface.link->type != CableType::Placeholder;
}

// Hints are about what NetSim simulates: placeholders and their cables never cause one.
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
            if (simulatedLink(*iface) && !iface->adminUp) // enabling it would change nothing otherwise
                out.push_back({dev->id(), QString("%1 is cabled but administratively down").arg(iface->name)});
            if (!iface->hasAddress)
                continue;
            for (Interface *other : broadcastDomain(*iface)) {
                if (other->hasAddress && other->address == iface->address) {
                    out.push_back({dev->id(), QString("Duplicate IP address %1 (also on %2)")
                                                  .arg(iface->address.toString(), other->device->name)});
                }
            }
        }
        // DHCP server: pools that cannot work as configured.
        const DhcpServer *dhcp = nullptr;
        if (dev->kind() == DeviceKind::Pc)
            dhcp = static_cast<const Pc *>(dev.get())->dhcpServer();
        else if (const auto *router = dynamic_cast<const Router *>(dev.get()))
            dhcp = &router->dhcpServer();
        if (dhcp) {
            for (const DhcpPool &pool : dhcp->pools()) {
                if (!pool.hasNetwork) {
                    out.push_back({dev->id(), QString("DHCP pool %1 has no network: it hands out nothing").arg(pool.name)});
                } else if (!pool.defaultRouter.isNull() && !pool.network.contains(pool.defaultRouter)) {
                    out.push_back({dev->id(), QString("DHCP pool %1: default gateway %2 is outside the pool's network %3")
                                                  .arg(pool.name, pool.defaultRouter.toString(), pool.network.toString())});
                }
            }
        }
        if (dev->kind() == DeviceKind::Pc && static_cast<const Pc *>(dev.get())->dhcpEnabled()) {
            const Pc *pc = static_cast<const Pc *>(dev.get());
            if (pc->dhcp().state() == DhcpClient::Failed && simulatedLink(pc->nic())) {
                out.push_back({dev->id(), QString("%1 got no answer from a DHCP server and gave itself %2. Its network needs "
                                                  "a DHCP pool, or a relay (helper address) on its router")
                                              .arg(dev->name, pc->nic().address.toString())});
            }
            continue; // gateway hints are about static settings
        }
        if (dev->kind() == DeviceKind::Pc) {
            const Pc *pc = static_cast<const Pc *>(dev.get());
            const Interface &nic = pc->nic();
            if (nic.hasAddress && !pc->hasGateway && simulatedLink(nic)) {
                // Only worth a hint when there is a router to use: an isolated LAN needs no gateway.
                bool routerPresent = false;
                for (Interface *other : broadcastDomain(nic))
                    routerPresent = routerPresent || other->device->kind() != DeviceKind::Pc;
                if (routerPresent) {
                    out.push_back({dev->id(), QString("No default gateway: %1 can only reach its own subnet %2")
                                                  .arg(dev->name, nic.network().toString())});
                }
            }
            if (nic.hasAddress && pc->hasGateway) {
                if (!nic.network().contains(pc->gateway)) {
                    out.push_back({dev->id(), QString("Gateway %1 is outside the PC's subnet %2")
                                                  .arg(pc->gateway.toString(), nic.network().toString())});
                } else if (simulatedLink(nic)) {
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
        const auto addressed = std::count_if(dev->interfaces().begin(), dev->interfaces().end(),
                                             [](const auto &i) { return i->hasAddress; });
        // One address is just management; two or more are meant to be routed between.
        if (addressed >= 2 && !mls->ipRouting)
            out.push_back({dev->id(), "IP routing is disabled: this switch will not forward between its networks"});
    }

    for (const auto &l : m_links) {
        if (l->type == CableType::Placeholder)
            continue;
        const Interface *a = l->a;
        const Interface *b = l->b;
        if (!l->compatible()) {
            const auto needed = autoCable(*a, *b);
            out.push_back({a->device->id(),
                           QString("Wrong cable between %1 and %2 %3: this needs a %4 cable, not %5")
                               .arg(a->name, b->device->name, b->name,
                                    needed ? cableTypeDisplayName(*needed) : QString("different"),
                                    cableTypeDisplayName(l->type))});
        }
        if (a->hasAddress && b->hasAddress && a->network() != b->network()) {
            out.push_back({a->device->id(),
                           QString("%1 (%2) and %3 %4 (%5) are in different subnets")
                               .arg(a->name, a->network().toString(), b->device->name, b->name,
                                    b->network().toString())});
        }
    }

    // VLAN mistakes on switch-to-switch and switch-to-router cables.
    for (const auto &l : m_links) {
        if (l->type == CableType::Placeholder)
            continue;
        const Interface *a = l->a;
        const Interface *b = l->b;
        const bool aSwitch = a->switchport, bSwitch = b->switchport;
        const auto trunk = [](const Interface *i) { return i->mode == SwitchportMode::Trunk; };
        if (aSwitch && bSwitch) {
            if (trunk(a) != trunk(b)) {
                const Interface *t = trunk(a) ? a : b;
                const Interface *o = trunk(a) ? b : a;
                out.push_back({t->device->id(), QString("%1 is a trunk but %2 %3 at the other end is an access port")
                                                     .arg(t->name, o->device->name, o->name)});
            } else if (trunk(a) && a->nativeVlan != b->nativeVlan) {
                out.push_back({a->device->id(), QString("Native VLAN mismatch: %1 uses %2, %3 %4 uses %5")
                                                     .arg(a->name).arg(a->nativeVlan).arg(b->device->name, b->name).arg(b->nativeVlan)});
            } else if (!trunk(a) && a->accessVlan != b->accessVlan) {
                out.push_back({a->device->id(), QString("%1 is in VLAN %2 but %3 %4 is in VLAN %5: the cable joins the two VLANs")
                                                     .arg(a->name).arg(a->accessVlan).arg(b->device->name, b->name).arg(b->accessVlan)});
            }
        }
        // Router-on-a-stick needs a trunk on the switch side.
        for (const auto &[routerPort, switchPort] : {std::pair(a, b), std::pair(b, a)}) {
            if (!switchPort->switchport || routerPort->isBridging())
                continue;
            bool hasSubinterfaces = false;
            for (const auto &iface : routerPort->device->interfaces())
                hasSubinterfaces = hasSubinterfaces || (iface->parent == routerPort && iface->dot1q > 0 && !iface->dot1qNative);
            if (hasSubinterfaces && !trunk(switchPort)) {
                out.push_back({switchPort->device->id(),
                               QString("%1 must be a trunk: %2 %3 uses VLAN subinterfaces")
                                   .arg(switchPort->name, routerPort->device->name, routerPort->name)});
            }
        }
    }
    // VLANs in use on a switch's ports but missing from its VLAN database.
    for (const auto &dev : m_devices) {
        const auto *sw = dynamic_cast<const MultilayerSwitch *>(dev.get());
        if (!sw)
            continue;
        QSet<int> reported;
        for (const auto &port : dev->interfaces()) {
            if (port->switchport && port->mode == SwitchportMode::Access && port->link
                && !sw->vlans().contains(port->accessVlan) && !reported.contains(port->accessVlan)) {
                reported.insert(port->accessVlan);
                out.push_back({dev->id(), QString("VLAN %1 is assigned to %2 but does not exist on this switch")
                                              .arg(port->accessVlan).arg(port->name)});
            }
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
        if (l->type == CableType::Placeholder)
            continue;
        const Device *a = l->a->device;
        const Device *b = l->b->device;
        if (!l->a->isBridging() || !l->b->isBridging())
            continue;
        const int ra = find(a->id());
        const int rb = find(b->id());
        if (ra == rb) {
            out.push_back({qMin(a->id(), b->id()),
                           QString("Switching loop: %1 and %2 are connected in a ring")
                               .arg(a->name, b->name)});
            break;
        }
        parent[ra] = rb;
    }
    return out;
}

} // namespace sim
