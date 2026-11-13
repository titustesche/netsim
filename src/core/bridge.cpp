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

void Bridge::receive(Interface &in, const EthernetFrame &frame,
                     const std::function<bool(const Interface &)> &member)
{
    m_device.traceEvent(&in, TraceAction::Received, frame);
    purgeExpired();
    if (!frame.src.isBroadcast())
        m_table[frame.src] = {frame.src, &in, m_device.sim().now()};

    if (!frame.dst.isBroadcast()) {
        const auto it = m_table.constFind(frame.dst);
        if (it != m_table.constEnd() && (!member || member(*it->port))) {
            if (it->port == &in)
                m_device.traceEvent(&in, TraceAction::Dropped, frame, "destination on ingress port");
            else
                m_device.send(*it->port, frame, TraceAction::Forwarded);
            return;
        }
    }
    for (const auto &port : m_device.interfaces()) {
        if (port.get() != &in && port->isUp() && (!member || member(*port)))
            m_device.send(*port, frame, TraceAction::Flooded);
    }
}

} // namespace sim
