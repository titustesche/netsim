#pragma once

#include "core/bridge.h"

namespace sim {

// Layer 2 learning switch. No IP address, no VLANs yet.
class Switch : public Device {
public:
    static constexpr Time kAgeingTime = Bridge::kAgeingTime;
    using MacEntry = Bridge::Entry;

    Switch(Topology &topology, int id, const DeviceModel &model);

    std::vector<MacEntry> macTable() const { return m_bridge.table(); }
    void clearMacTable() { m_bridge.clear(); }

    void receive(Interface &in, const EthernetFrame &frame) override { m_bridge.receive(in, frame); }
    void linkStateChanged(Interface &iface) override;

private:
    Bridge m_bridge;
};

// Layer 1 repeater: every frame goes out of every other port, nothing is learned.
class Hub : public Device {
public:
    Hub(Topology &topology, int id, const DeviceModel &model);
    void receive(Interface &in, const EthernetFrame &frame) override;
};

} // namespace sim
