#include "core/device.h"

#include "core/topology.h"

#include <algorithm>

namespace sim {

namespace {
// The clock rate of a serial port nobody configured: Packet Tracer 9.0.1 writes
// " clock rate 2000000" and sets the clock-rate flag on every serial port of the cards it fits
// itself (its 1941/2911 HWIC-2T, ISR4331 NIM-2T and 1841 WIC-2T in the library files, and its
// re-save of NetSim's fitted cards at Packet Tracer stop 4).
constexpr quint32 kPacketTracerClockRate = 2000000;
// The network a wireless card nobody configured joins: every computer's WIRELESS_CLIENT in Packet
// Tracer 9.0.1's library files (End Devices, modules, missing_devices) holds SSID "Default" with
// open authentication, the same as its access points' WIRELESS_SERVER (AccessPoint's defaults).
const QString kPacketTracerSsid = QStringLiteral("Default");
}

Interface *Interface::peer() const
{
    if (!link)
        return nullptr;
    return link->a == this ? link->b : link->a;
}

bool Interface::isUp() const
{
    if (parent)
        return adminUp && dot1q > 0 && parent->isUp();
    if (svi > 0)
        return adminUp && device->vlanInterfaceUp(*this);
    const Interface *other = peer();
    return adminUp && other && other->adminUp && link->compatible();
}

bool Interface::carriesVlan(int vlan) const
{
    if (mode == SwitchportMode::Access)
        return accessVlan == vlan;
    return allowedVlans.isEmpty() || allowedVlans.contains(vlan);
}

bool Interface::isBridging() const
{
    const DeviceKind kind = device->kind();
    if (isVirtual() || media == PortMedia::Other)
        return false;
    return kind == DeviceKind::Switch || kind == DeviceKind::Hub || kind == DeviceKind::AccessPoint || switchport;
}

QString cableTypeName(CableType type)
{
    switch (type) {
    case CableType::CopperStraight: return "straight";
    case CableType::CopperCross: return "cross";
    case CableType::Fiber: return "fiber";
    case CableType::Serial: return "serial";
    case CableType::Wireless: return "wireless";
    case CableType::Placeholder: return "placeholder";
    }
    return {};
}

QString cableTypeDisplayName(CableType type)
{
    switch (type) {
    case CableType::CopperStraight: return "straight-through";
    case CableType::CopperCross: return "crossover";
    case CableType::Fiber: return "fibre";
    case CableType::Serial: return "serial";
    case CableType::Wireless: return "wireless";
    case CableType::Placeholder: return "not simulated";
    }
    return {};
}

std::optional<CableType> cableTypeFromName(const QString &name)
{
    for (CableType type : {CableType::CopperStraight, CableType::CopperCross, CableType::Fiber, CableType::Serial}) {
        if (cableTypeName(type) == name)
            return type;
    }
    return std::nullopt;
}

PortMedia cableMedia(CableType type)
{
    switch (type) {
    case CableType::CopperStraight:
    case CableType::CopperCross: return PortMedia::Copper;
    case CableType::Fiber: return PortMedia::Fiber;
    case CableType::Serial: return PortMedia::Serial;
    case CableType::Wireless: return PortMedia::Wireless;
    case CableType::Placeholder: return PortMedia::Other;
    }
    return PortMedia::Copper;
}

std::optional<CableType> autoCable(const Interface &a, const Interface &b)
{
    if (a.media != b.media)
        return std::nullopt;
    switch (a.media) {
    case PortMedia::Fiber: return CableType::Fiber;
    case PortMedia::Serial: return CableType::Serial;
    case PortMedia::Wireless: return CableType::Wireless;
    case PortMedia::Other: return std::nullopt; // only placeholder cables, never chosen automatically
    case PortMedia::Copper: break;
    }
    return a.mdix == b.mdix ? CableType::CopperCross : CableType::CopperStraight;
}

bool Link::compatible() const
{
    return type == CableType::Placeholder || autoCable(*a, *b) == type;
}

QString Interface::shortName() const
{
    QString n = name;
    n.replace("GigabitEthernet", "Gi");
    n.replace("FastEthernet", "Fa");
    n.replace("Serial", "Se");
    n.replace("Wireless", "Wl");
    n.replace("Vlan", "Vl");
    return n;
}

Device::Device(Topology &topology, int id, const DeviceModel &model)
    : m_topology(topology), m_id(id), m_model(model), m_modules(size_t(model.slotCount())),
      m_owner(topology.sim().newOwner())
{
}

void Device::createModelPorts(bool adminUp, bool mdix, bool switchport)
{
    m_portsUp = adminUp;
    m_mdix = mdix;
    m_switchport = switchport;
    for (const PortSpec &port : m_model.ports) {
        Interface &iface = addInterface(port.name, adminUp);
        iface.media = port.media;
        iface.ptType = port.ptType;
        iface.mdix = mdix;
        iface.switchport = switchport;
        if (port.media == PortMedia::Serial)
            iface.clockRate = kPacketTracerClockRate;
        if (port.media == PortMedia::Wireless)
            iface.ssid = kPacketTracerSsid;
    }
    for (int index = 0; index < m_model.slotCount(); ++index) {
        if (!m_model.defaultModules[size_t(index)].isEmpty())
            setModuleUncabled(index, m_model.defaultModules[size_t(index)]);
    }
}

QString Device::moduleInSlot(int slotIndex) const
{
    return slotIndex >= 0 && slotIndex < int(m_modules.size()) ? m_modules[size_t(slotIndex)] : QString();
}

QString Device::unsimulatedModule(int slotIndex) const
{
    if (const auto it = unsimulatedModules.constFind(slotIndex); it != unsimulatedModules.constEnd() && !it->isEmpty())
        return *it;
    for (const auto &iface : m_interfaces) {
        if (iface->media == PortMedia::Other && iface->slot == slotIndex && slotIndex >= 0)
            return QStringLiteral("module");
    }
    return {};
}

QString Device::slotContent(int slotIndex) const
{
    const QString module = moduleInSlot(slotIndex);
    return module.isEmpty() ? unsimulatedModule(slotIndex) : module;
}

Result Device::setModuleUncabled(int slotIndex, const QString &moduleId)
{
    if (slotIndex < 0 || slotIndex >= int(m_modules.size()))
        return Result::fail(QString("%1 has no slot %2").arg(m_model.displayName).arg(slotIndex));
    const ModuleSpec *module = nullptr;
    if (moduleId.isEmpty() && !slotMayBeEmpty(slotIndex))
        return Result::fail("This slot cannot be left empty");
    if (!moduleId.isEmpty()) {
        module = findModule(moduleId);
        if (!module || !moduleFits(m_model, slotIndex, *module))
            return Result::fail(QString("Module %1 does not fit slot %2 of a %3")
                                    .arg(moduleId, m_model.moduleSlots[size_t(slotIndex)].label, m_model.displayName));
    }
    for (auto it = m_interfaces.begin(); it != m_interfaces.end();) {
        if ((*it)->slot == slotIndex) { // includes the subinterfaces of the module's ports
            interfaceRemoved(**it);
            it = m_interfaces.erase(it);
        } else {
            ++it;
        }
    }
    m_modules[size_t(slotIndex)] = module ? module->id : QString();
    if (module) {
        // Keep ports ordered: built-in first, then modules by slot (ports NetSim does not
        // simulate and internal ports stay last).
        auto position = m_interfaces.begin();
        while (position != m_interfaces.end() && !(*position)->internal && (*position)->media != PortMedia::Other
               && (*position)->slot < slotIndex)
            ++position;
        for (const PortSpec &port : module->ports) {
            auto iface = std::make_unique<Interface>();
            iface->name = port.name.arg(m_model.moduleSlots[size_t(slotIndex)].label);
            iface->adminUp = m_portsUp;
            iface->mac = m_topology.allocateMac();
            iface->device = this;
            iface->media = port.media;
            iface->ptType = port.ptType;
            iface->mdix = m_mdix;
            iface->switchport = m_switchport;
            iface->slot = slotIndex;
            if (port.media == PortMedia::Serial)
                iface->clockRate = kPacketTracerClockRate;
            if (port.media == PortMedia::Wireless)
                iface->ssid = kPacketTracerSsid;
            position = m_interfaces.insert(position, std::move(iface)) + 1;
        }
    }
    return Result::success();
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
        if (!iface->link && !iface->isVirtual())
            return iface.get(); // callers that care about media use Topology::freePortPair
    }
    return nullptr;
}

Interface &Device::addOtherPort(const QString &name, const QString &ptType, int slot)
{
    auto iface = std::make_unique<Interface>();
    iface->name = name;
    iface->adminUp = true; // nothing to shut down: it carries no traffic
    iface->mac = m_topology.allocateMac();
    iface->media = PortMedia::Other;
    iface->ptType = ptType;
    iface->slot = slot;
    iface->device = this;
    // After the model's ports, before NetSim's own internal ports.
    const auto position = std::find_if(m_interfaces.begin(), m_interfaces.end(), [](const auto &i) { return i->internal; });
    return **m_interfaces.insert(position, std::move(iface));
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

Interface &Device::insertInterface(std::unique_ptr<Interface> iface, const Interface *after)
{
    iface->device = this;
    auto position = m_interfaces.end();
    if (after) {
        position = std::find_if(m_interfaces.begin(), m_interfaces.end(),
                                [&](const auto &i) { return i.get() == after; });
        if (position != m_interfaces.end())
            ++position;
    }
    return **m_interfaces.insert(position, std::move(iface));
}

void Device::removeInterface(Interface &iface)
{
    const auto it = std::find_if(m_interfaces.begin(), m_interfaces.end(),
                                 [&](const auto &i) { return i.get() == &iface; });
    if (it == m_interfaces.end())
        return;
    interfaceRemoved(iface);
    m_interfaces.erase(it);
}

void Device::send(Interface &sender, const EthernetFrame &original, TraceAction action)
{
    if (!sender.isUp()) {
        traceEvent(&sender, TraceAction::Dropped, original, "interface down");
        return;
    }
    if (sender.svi > 0) {
        sendFromVlanInterface(sender, original, action);
        return;
    }
    // A subinterface uses its parent's cable and tags its frames with its VLAN.
    Interface &out = sender.parent ? *sender.parent : sender;
    EthernetFrame frame = original;
    if (sender.parent)
        frame.vlan = sender.dot1qNative ? std::nullopt : std::optional<quint16>(quint16(sender.dot1q));
    if (out.link->type == CableType::Placeholder) {
        traceEvent(&out, TraceAction::Dropped, frame, "not simulated yet");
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
