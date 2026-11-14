#pragma once

#include "core/dhcp.h"
#include "core/ipstack.h"

namespace sim {

struct Route {
    Ipv4Network network;
    Ipv4Address nextHop;        // null for connected routes
    Interface *iface = nullptr; // egress interface (resolved for static routes)
    bool connected = false;
};

// Layer 3 router with connected and static routes.
class Router : public Device {
public:
    static constexpr int kDefaultTtl = 255;

    Router(Topology &topology, int id, const DeviceModel &model);

    IpStack &ip() { return m_ip; }
    IpStack *ipStack() override { return &m_ip; }
    DhcpServer &dhcpServer() { return m_dhcp; }
    const DhcpServer &dhcpServer() const { return m_dhcp; }
    // DHCP relay: client broadcasts arriving on `iface` are passed on to `server`.
    void setHelperAddress(Interface &iface, std::optional<Ipv4Address> server);
    // False on a multilayer switch until "ip routing" is enabled: it then only
    // answers for its own addresses and forwards nothing.
    bool ipRouting = true;

    Result setInterfaceAddress(Interface &iface, Ipv4Address address, int prefix);
    void clearInterfaceAddress(Interface &iface);

    // Subinterfaces ("router on a stick"): one per VLAN on a port cabled to a trunk.
    // `number` is the part after the dot; the VLAN is set with setEncapsulation().
    Result addSubinterface(Interface &parent, int number, Interface **created = nullptr);
    void removeSubinterface(Interface &subinterface);
    Result setEncapsulation(Interface &subinterface, int vlan, bool native = false);
    Interface *subinterfaceFor(const Interface &parent, std::optional<quint16> tag) const;

    Result addStaticRoute(Ipv4Network network, Ipv4Address nextHop);
    bool removeStaticRoute(Ipv4Network network, Ipv4Address nextHop);
    const std::vector<Route> &staticRoutes() const { return m_static; }

    // Active routes: connected networks of interfaces that are up, plus static routes
    // whose next hop lies in one of those networks. Sorted by network.
    std::vector<Route> routingTable() const;
    // Longest-prefix match over the active routes.
    std::optional<Route> lookup(Ipv4Address destination) const;

    // Originates a packet. A null source is replaced by the egress interface address.
    // Returns false if there is no route (traced as a drop).
    bool sendPacket(Ipv4Packet packet);

    void receive(Interface &in, const EthernetFrame &frame) override;
    void linkStateChanged(Interface &iface) override;

protected:
    void interfaceRemoved(Interface &iface) override { m_ip.interfaceDown(iface); }

private:
    void forward(Interface &in, const EthernetFrame &frame, Ipv4Packet packet);
    void sendIcmpError(Interface &in, const Ipv4Packet &offending, IcmpMessage::Type type);

    void handleDhcp(Interface *in, const Ipv4Packet &packet);

    IpStack m_ip;
    DhcpServer m_dhcp;
    std::vector<Route> m_static;
};

} // namespace sim
