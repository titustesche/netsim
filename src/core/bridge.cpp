#include "core/bridge.h"

#include <algorithm>

namespace sim {

void Bridge::purgeExpired() const
{
    const Time now = m_device.sim().now();
    for (auto it = m_table.begin(); it != m_table.end();) {
        if (now - it->learnedAt > kAgeingTime)
            it = m_table.erase(it);
        else
            ++it;
    }
}

std::vector<Bridge::Entry> Bridge::table() const
{
    purgeExpired();
    std::vector<Entry> entries(m_table.begin(), m_table.end());
    const auto portIndex = [this](const Interface *port) {
        const auto &ifaces = m_device.interfaces();
        for (size_t i = 0; i < ifaces.size(); ++i) {
            if (ifaces[i].get() == port)
                return int(i);
        }
        return -1;
    };
    std::sort(entries.begin(), entries.end(), [&](const Entry &a, const Entry &b) {
        if (a.vlan != b.vlan)
            return a.vlan < b.vlan;
        const int pa = portIndex(a.port), pb = portIndex(b.port);
        return pa != pb ? pa < pb : a.mac < b.mac;
    });
    return entries;
}

void Bridge::forget(const Interface &port)
{
    for (auto it = m_table.begin(); it != m_table.end();) {
        if (it->port == &port)
            it = m_table.erase(it);
        else
            ++it;
    }
}

void Bridge::forgetVlan(int vlan)
{
    for (auto it = m_table.begin(); it != m_table.end();) {
        if (it->vlan == vlan)
            it = m_table.erase(it);
        else
            ++it;
    }
}

std::optional<int> Bridge::classify(const Interface &port, std::optional<quint16> tag, QString *reason)
{
    if (port.mode == SwitchportMode::Access) {
        if (tag) {
            if (reason)
                *reason = "VLAN-tagged frame on an access port";
            return std::nullopt;
        }
        return port.accessVlan;
    }
    const int vlan = tag ? int(*tag) : port.nativeVlan;
    if (!port.carriesVlan(vlan)) {
        if (reason)
            *reason = QString("VLAN %1 is not allowed on this trunk").arg(vlan);
        return std::nullopt;
    }
    return vlan;
}

void Bridge::receive(Interface &in, const EthernetFrame &tagged)
{
    QString reason;
    const std::optional<int> vlan = classify(in, tagged.vlan, &reason);
    if (!vlan) {
        m_device.traceEvent(&in, TraceAction::Dropped, tagged, reason);
        return;
    }
    if (!m_host->vlanExists(*vlan)) {
        m_device.traceEvent(&in, TraceAction::Dropped, tagged, QString("VLAN %1 does not exist on this switch").arg(*vlan));
        return;
    }
    m_device.traceEvent(&in, TraceAction::Received, tagged);
    purgeExpired();
    EthernetFrame frame = tagged;
    frame.vlan.reset(); // inside the switch the VLAN is carried alongside, not in the frame
    if (!frame.src.isBroadcast())
        m_table[Key{*vlan, frame.src}] = {frame.src, &in, m_device.sim().now(), *vlan};
    forward(*vlan, frame, &in, TraceAction::Forwarded);
}

void Bridge::originate(int vlan, const EthernetFrame &frame, TraceAction action)
{
    purgeExpired();
    forward(vlan, frame, nullptr, action);
}

void Bridge::forward(int vlan, const EthernetFrame &frame, Interface *ingress, TraceAction unicastAction)
{
    Interface *local = ingress ? m_host->vlanInterface(vlan) : nullptr;
    if (local && frame.dst == local->mac) {
        m_host->vlanInterfaceReceive(*local, frame);
        return;
    }
    if (!frame.dst.isBroadcast()) {
        const auto it = m_table.constFind(Key{vlan, frame.dst});
        if (it != m_table.constEnd() && it->port->carriesVlan(vlan)) {
            if (it->port == ingress)
                m_device.traceEvent(ingress, TraceAction::Dropped, frame, "destination on ingress port");
            else
                egress(*it->port, vlan, frame, unicastAction);
            return;
        }
    }
    for (const auto &port : m_device.interfaces()) {
        if (port.get() != ingress && port->isBridging() && port->carriesVlan(vlan) && port->isUp())
            egress(*port, vlan, frame, TraceAction::Flooded);
    }
    if (local && frame.dst.isBroadcast())
        m_host->vlanInterfaceReceive(*local, frame);
}

void Bridge::egress(Interface &port, int vlan, const EthernetFrame &untagged, TraceAction action)
{
    EthernetFrame frame = untagged;
    if (port.mode == SwitchportMode::Trunk && vlan != port.nativeVlan)
        frame.vlan = quint16(vlan);
    m_device.send(port, frame, action);
}

} // namespace sim
