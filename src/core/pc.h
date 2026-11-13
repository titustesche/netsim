#pragma once

#include "core/ipstack.h"

namespace sim {

// End device with a single network interface and a default gateway.
class Pc : public Device {
public:
    static constexpr int kDefaultTtl = 128;

    Pc(Topology &topology, int id, const DeviceModel &model);

    IpStack &ip() { return m_ip; }
    IpStack *ipStack() override { return &m_ip; }
    Interface &nic() const { return *interfaces().front(); }

    Ipv4Address gateway;
    bool hasGateway = false;

    Result setAddress(Ipv4Address address, int prefix);
    void clearAddress();
    Result setGateway(std::optional<Ipv4Address> gateway);

    // Originates a packet. A null source is replaced by the PC's address.
    // Unsendable packets are traced as drops ("no IP address", "no gateway") and
    // return false; true means the packet was sent or queued for ARP.
    bool sendPacket(Ipv4Packet packet);

    void receive(Interface &in, const EthernetFrame &frame) override;
    void linkStateChanged(Interface &iface) override;

protected:
    bool modulePortAdminUp() const override { return true; }
    bool slotMayBeEmpty() const override { return false; }
    void interfaceRemoved(Interface &iface) override { m_ip.interfaceDown(iface); }

private:
    IpStack m_ip;
};

} // namespace sim
