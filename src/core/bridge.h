#pragma once

#include "core/device.h"

#include <QHash>

namespace sim {

// What a bridge needs to know from the switch it belongs to. A plain bridge (an access
// point) uses the defaults: every VLAN exists and there are no VLAN interfaces.
class BridgeHost {
public:
    virtual ~BridgeHost() = default;
    virtual bool vlanExists(int) const { return true; }
    // The switch's own (up) layer 3 interface in a VLAN, if any.
    virtual Interface *vlanInterface(int) const { return nullptr; }
    virtual void vlanInterfaceReceive(Interface &, const EthernetFrame &) {}
};

// VLAN-aware transparent bridging with MAC learning. Member ports are the device's
// bridging ports; each is an access port (one VLAN, untagged) or a trunk (802.1Q).
class Bridge {
public:
    static constexpr Time kAgeingTime = 300 * kSec;

    explicit Bridge(Device &device, BridgeHost *host = nullptr) : m_device(device), m_host(host ? host : &m_defaultHost) {}

    struct Entry {
        MacAddress mac;
        Interface *port = nullptr;
        Time learnedAt = 0;
        int vlan = 1;
    };
    // Live entries sorted by VLAN, port, MAC; expired ones are purged.
    std::vector<Entry> table() const;
    void clear() { m_table.clear(); }
    void forget(const Interface &port);
    void forgetVlan(int vlan);

    // A frame arrived on a member port.
    void receive(Interface &in, const EthernetFrame &frame);
    // The switch itself sends a frame into a VLAN (from its VLAN interface).
    void originate(int vlan, const EthernetFrame &frame, TraceAction action);

    // The VLAN a frame arriving on `port` with this tag belongs to, or nullopt with a
    // reason when the port does not accept it.
    static std::optional<int> classify(const Interface &port, std::optional<quint16> tag, QString *reason = nullptr);

private:
    struct Key {
        int vlan;
        MacAddress mac;
        friend bool operator==(const Key &a, const Key &b) { return a.vlan == b.vlan && a.mac == b.mac; }
    };
    friend size_t qHash(const Key &key, size_t seed = 0) { return qHashMulti(seed, key.vlan, key.mac.value()); }

    void purgeExpired() const;
    // Forwards an untagged frame within `vlan`; `ingress` is null for locally originated frames.
    void forward(int vlan, const EthernetFrame &frame, Interface *ingress, TraceAction unicastAction);
    void egress(Interface &port, int vlan, const EthernetFrame &frame, TraceAction action);

    Device &m_device;
    BridgeHost m_defaultHost;
    BridgeHost *m_host;
    mutable QHash<Key, Entry> m_table;
};

} // namespace sim
