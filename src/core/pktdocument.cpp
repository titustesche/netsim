#include "core/pktdocument.h"

#include "core/multilayerswitch.h"
#include "core/pc.h"
#include "core/switch.h"

namespace sim {

bool PtLinkKey::operator==(const PtLinkKey &other) const
{
    return fromRef == other.fromRef && fromPort == other.fromPort && toRef == other.toRef && toPort == other.toPort;
}

namespace {

ptxml::Element *networkList(const ptxml::Element *root, QStringView list)
{
    const ptxml::Element *network = root ? root->child(u"NETWORK") : nullptr;
    return network ? network->child(list) : nullptr;
}

} // namespace

ptxml::Element *PktDocument::device(const QString &ref) const
{
    const ptxml::Element *devices = networkList(root.get(), u"DEVICES");
    if (!devices || ref.isEmpty())
        return nullptr;
    for (ptxml::Element *device : devices->all(u"DEVICE")) {
        const ptxml::Element *engine = device->child(u"ENGINE");
        if (engine && engine->textOf(u"SAVE_REF_ID") == ref)
            return device;
    }
    return nullptr;
}

ptxml::Element *PktDocument::link(const PtLinkKey &key) const
{
    const ptxml::Element *links = networkList(root.get(), u"LINKS");
    if (!links)
        return nullptr;
    for (ptxml::Element *link : links->all(u"LINK")) {
        const ptxml::Element *cable = link->child(u"CABLE");
        const auto ports = cable ? cable->all(u"PORT") : std::vector<ptxml::Element *>();
        if (ports.size() == 2
            && PtLinkKey{cable->textOf(u"FROM"), ports[0]->text.trimmed(), cable->textOf(u"TO"), ports[1]->text.trimmed()} == key)
            return link;
    }
    return nullptr;
}

namespace {

OwnedPort ownedPort(const Interface &iface)
{
    OwnedPort port;
    port.name = iface.name;
    if (iface.hasAddress) {
        port.ip = iface.address.toString();
        port.subnet = iface.network().mask().toString();
    }
    port.power = iface.adminUp;
    port.description = iface.description;
    port.clockRateSet = iface.clockRate != 0;
    port.clockRate = iface.clockRate;
    return port;
}

// NetSim's open network is Packet Tracer's AUTHEN_TYPE 0, a network with a key is WPA2-PSK (4).
void setWirelessState(OwnedState &state, const QString &ssid, const QString &key)
{
    state.ssid = ssid;
    state.wirelessKey = key;
    state.wirelessAuth = key.isEmpty() ? QStringLiteral("0") : QStringLiteral("4");
}

} // namespace

OwnedState ownedState(const Device &device)
{
    OwnedState state;
    state.name = device.name;
    for (int slot = 0; slot < device.model().slotCount(); ++slot)
        state.modules.push_back(device.slotContent(slot));
    state.x = device.x;
    state.y = device.y;
    if (const auto *pc = dynamic_cast<const Pc *>(&device)) {
        // A computer's network card: its static address and gateway, or DHCP (whatever lease
        // it holds is the simulation's, not configuration).
        if (pc->interfaces().empty())
            return state;
        OwnedPort nic;
        nic.name = pc->nic().name;
        nic.power = pc->nic().adminUp;
        nic.dhcp = pc->dhcpEnabled();
        if (!nic.dhcp) {
            if (pc->nic().hasAddress) {
                nic.ip = pc->nic().address.toString();
                nic.subnet = pc->nic().network().mask().toString();
            }
            if (pc->hasGateway)
                nic.gateway = pc->gateway.toString();
        }
        state.ports.push_back(nic);
        if (pc->nic().media == PortMedia::Wireless)
            setWirelessState(state, pc->nic().ssid, pc->nic().wirelessKey);
    } else if (dynamic_cast<const Router *>(&device)) {
        // Routers and switches: the hostname, the ports NetSim simulates and the configuration.
        state.hostname = device.hostname;
        for (const auto &iface : device.interfaces()) {
            if (!iface->isVirtual() && !iface->internal && iface->media != PortMedia::Other)
                state.ports.push_back(ownedPort(*iface));
        }
        state.config = ownedRunningConfig(device);
        if (const auto *sw = dynamic_cast<const MultilayerSwitch *>(&device)) {
            for (auto it = sw->vlans().begin(); it != sw->vlans().end(); ++it) {
                if (it.key() != 1 && (it.key() < 1002 || it.key() > 1005))
                    state.vlans.insert(it.key(), it.value());
            }
        }
    }
    if (const auto *ap = dynamic_cast<const AccessPoint *>(&device))
        setWirelessState(state, ap->ssid, ap->wirelessKey);
    // Placeholders and hubs: name and position.
    return state;
}

OwnedLink ownedLink(const Link &link)
{
    OwnedLink owned;
    switch (link.type) {
    case CableType::CopperStraight:
        owned.medium = QStringLiteral("eCopper");
        owned.cableType = QStringLiteral("eStraightThrough");
        break;
    case CableType::CopperCross:
        owned.medium = QStringLiteral("eCopper");
        owned.cableType = QStringLiteral("eCrossOver");
        break;
    case CableType::Fiber:
        owned.medium = QStringLiteral("eFiber");
        owned.cableType = QStringLiteral("eMultiMode");
        break;
    case CableType::Serial:
        owned.medium = QStringLiteral("eSerial");
        break;
    case CableType::Placeholder:
        owned.medium = link.ptMedium;
        owned.cableType = link.ptCableType;
        break;
    case CableType::Wireless:
        break;
    }
    return owned;
}

std::unique_ptr<PktDocument> PktDocument::clone() const
{
    auto copy = std::make_unique<PktDocument>();
    copy->root = root ? root->clone() : nullptr;
    copy->majorVersion = majorVersion;
    copy->deviceRef = deviceRef;
    copy->linkKey = linkKey;
    copy->snapshot = snapshot;
    copy->linkSnapshot = linkSnapshot;
    return copy;
}

} // namespace sim
