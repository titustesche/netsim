#pragma once

#include "core/device.h"

#include <QHash>
#include <QMap>

namespace sim {

constexpr Time kArpTimeout = 2 * kSec;

// The IP host behaviour shared by PCs and routers: ARP, delivery of packets addressed
// to the device, echo replies, and ICMP listeners for ping/traceroute.
class IpStack {
public:
    IpStack(Device &device, int defaultTtl);

    struct ArpEntry {
        Ipv4Address ip;
        MacAddress mac;
        Interface *iface = nullptr;
    };
    std::vector<ArpEntry> arpTable() const; // sorted by address
    void clearArp();

    bool isLocalAddress(Ipv4Address address) const;

    // Sends `packet` out of `out` to the layer 2 neighbour `nextHop`, resolving its MAC
    // with ARP first if necessary. Unresolved packets are dropped after kArpTimeout.
    void sendVia(Interface &out, Ipv4Address nextHop, const Ipv4Packet &packet,
                 TraceAction action = TraceAction::Sent);

    // Handles ARP and IP packets addressed to this device. Returns false only for an IP
    // packet addressed elsewhere, which the caller forwards (router) or drops (PC).
    bool handleFrame(Interface &in, const EthernetFrame &frame);

    // Sends to everyone on the interface's network (layer 2 broadcast, no ARP). Works
    // without an address on the interface, which is what a DHCP client needs.
    void sendBroadcast(Interface &out, const Ipv4Packet &packet);

    // UDP: `handler` gets packets for `port` that are addressed to this device or broadcast.
    // `in` is the receiving interface (null for packets the device sent to itself).
    using UdpHandler = std::function<void(Interface *in, const Ipv4Packet &)>;
    void setUdpHandler(quint16 port, UdpHandler handler);

    // If `packet` is addressed to this device, delivers it locally (asynchronously,
    // without touching a cable) and returns true.
    bool loopbackIfLocal(const Ipv4Packet &packet);

    // Set by the owning device: originates a packet using its routing rules.
    std::function<bool(Ipv4Packet)> originate;

    using IcmpListener = std::function<void(const Ipv4Packet &)>;
    int addListener(IcmpListener listener);
    void removeListener(int id);

    quint16 nextPacketId() { return ++m_packetId; }
    quint16 allocateIcmpId() { return ++m_icmpId; }
    int defaultTtl() const { return m_defaultTtl; }

    // Forget ARP entries and queued packets of an interface that went down or was readdressed.
    void interfaceDown(Interface &iface);

private:
    struct Pending {
        Ipv4Packet packet;
        TraceAction action;
    };
    struct PendingKey {
        Interface *iface;
        Ipv4Address nextHop;
        friend bool operator<(const PendingKey &a, const PendingKey &b)
        {
            return a.iface != b.iface ? a.iface < b.iface : a.nextHop < b.nextHop;
        }
    };
    struct PendingQueue {
        quint64 token = 0;
        std::vector<Pending> packets;
    };

    void deliverLocal(Interface *in, const Ipv4Packet &packet);
    QHash<quint16, UdpHandler> m_udp;
    void learn(Interface &iface, Ipv4Address ip, MacAddress mac);
    void handleArp(Interface &in, const EthernetFrame &frame, const ArpPacket &arp);

    Device &m_device;
    int m_defaultTtl;
    QHash<Ipv4Address, ArpEntry> m_arp;
    QMap<PendingKey, PendingQueue> m_pending;
    quint64 m_lastToken = 0;
    QMap<int, IcmpListener> m_listeners;
    int m_lastListener = 0;
    quint16 m_packetId = 0;
    quint16 m_icmpId = 0;
};

} // namespace sim
