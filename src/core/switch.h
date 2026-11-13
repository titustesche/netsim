#pragma once

#include "core/device.h"

#include <QHash>

namespace sim {

// Layer 2 learning switch. No IP address, no VLANs in v0.1.
class Switch : public Device {
public:
    static constexpr Time kAgeingTime = 300 * kSec;

    Switch(Topology &topology, int id);

    struct MacEntry {
        MacAddress mac;
        Interface *port = nullptr;
        Time learnedAt = 0;
    };
    // Live entries sorted by port then MAC; expired ones are purged.
    std::vector<MacEntry> macTable() const;
    void clearMacTable();

    void receive(Interface &in, const EthernetFrame &frame) override;
    void linkStateChanged(Interface &iface) override;

private:
    void purgeExpired() const;
    mutable QHash<MacAddress, MacEntry> m_table;
};

} // namespace sim
