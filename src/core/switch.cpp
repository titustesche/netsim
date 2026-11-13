#include "core/switch.h"

#include <algorithm>

namespace sim {

Switch::Switch(Topology &topology, int id) : Device(topology, id, DeviceKind::Switch)
{
    for (int n = 1; n <= 24; ++n)
        addInterface(QString("FastEthernet0/%1").arg(n), true);
    for (int n = 1; n <= 2; ++n)
        addInterface(QString("GigabitEthernet0/%1").arg(n), true);
}

void Switch::purgeExpired() const
{
    const Time now = sim().now();
    for (auto it = m_table.begin(); it != m_table.end();) {
        if (now - it->learnedAt > kAgeingTime)
            it = m_table.erase(it);
        else
            ++it;
    }
}

std::vector<Switch::MacEntry> Switch::macTable() const
{
    purgeExpired();
    std::vector<MacEntry> entries(m_table.begin(), m_table.end());
    const auto portIndex = [this](const Interface *port) {
        const auto &ifaces = interfaces();
        for (size_t i = 0; i < ifaces.size(); ++i) {
            if (ifaces[i].get() == port)
                return int(i);
        }
        return -1;
    };
    std::sort(entries.begin(), entries.end(), [&](const MacEntry &a, const MacEntry &b) {
        const int pa = portIndex(a.port), pb = portIndex(b.port);
        return pa != pb ? pa < pb : a.mac < b.mac;
    });
    return entries;
}

void Switch::clearMacTable()
{
    m_table.clear();
}

void Switch::linkStateChanged(Interface &iface)
{
    if (iface.isUp())
        return;
    for (auto it = m_table.begin(); it != m_table.end();) {
        if (it->port == &iface)
            it = m_table.erase(it);
        else
            ++it;
    }
}

void Switch::receive(Interface &in, const EthernetFrame &frame)
{
    traceEvent(&in, TraceAction::Received, frame);
    purgeExpired();
    if (!frame.src.isBroadcast())
        m_table[frame.src] = {frame.src, &in, sim().now()};

    if (!frame.dst.isBroadcast()) {
        const auto it = m_table.constFind(frame.dst);
        if (it != m_table.constEnd()) {
            if (it->port == &in)
                traceEvent(&in, TraceAction::Dropped, frame, "destination on ingress port");
            else
                send(*it->port, frame, TraceAction::Forwarded);
            return;
        }
    }
    for (const auto &port : interfaces()) {
        if (port.get() != &in && port->isUp())
            send(*port, frame, TraceAction::Flooded);
    }
}

} // namespace sim
