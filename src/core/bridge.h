#pragma once

#include "core/device.h"

#include <QHash>
#include <functional>

namespace sim {

// Transparent bridging with MAC learning, shared by switches and the switchports
// of a multilayer switch.
class Bridge {
public:
    static constexpr Time kAgeingTime = 300 * kSec;

    explicit Bridge(Device &device) : m_device(device) {}

    struct Entry {
        MacAddress mac;
        Interface *port = nullptr;
        Time learnedAt = 0;
    };
    // Live entries sorted by port then MAC; expired ones are purged.
    std::vector<Entry> table() const;
    void clear() { m_table.clear(); }
    void forget(const Interface &port);

    // Learns the source and forwards or floods among the ports for which `member` is true.
    void receive(Interface &in, const EthernetFrame &frame,
                 const std::function<bool(const Interface &)> &member = nullptr);

private:
    void purgeExpired() const;
    Device &m_device;
    mutable QHash<MacAddress, Entry> m_table;
};

} // namespace sim
