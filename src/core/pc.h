#pragma once

#include "core/dhcp.h"
#include "core/ipstack.h"

#include <memory>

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

    // Static configuration. Refused while the address comes from DHCP.
    Result setAddress(Ipv4Address address, int prefix);
    void clearAddress();
    Result setGateway(std::optional<Ipv4Address> gateway);

    // ---- DHCP client ----
    bool dhcpEnabled() const { return m_dhcpEnabled; }
    // Turning it on drops the static address and asks for one; turning it off keeps
    // nothing (the user enters a static address next).
    void setDhcpEnabled(bool enabled);
    void renewDhcp();
    void releaseDhcp();
    DhcpClient &dhcp() { return *m_dhcp; }
    const DhcpClient &dhcp() const { return *m_dhcp; }
    // Used by the DHCP client: sets address and gateway without the static-mode check.
    void applyLease(Ipv4Address address, int prefix, std::optional<Ipv4Address> gateway);
    void leaseEnded(); // used by the DHCP client: the address is gone

    // The server device can hand out addresses itself.
    DhcpServer *dhcpServer() const { return m_dhcpServer.get(); }

    void topologyChanged() override;

    // Originates a packet. A null source is replaced by the PC's address.
    // Unsendable packets are traced as drops ("no IP address", "no gateway") and
    // return false; true means the packet was sent or queued for ARP.
    bool sendPacket(Ipv4Packet packet);

    void receive(Interface &in, const EthernetFrame &frame) override;
    void linkStateChanged(Interface &iface) override;

protected:
    bool modulePortAdminUp() const override { return true; }
    bool slotMayBeEmpty() const override { return false; }
    void interfaceRemoved(Interface &iface) override
    {
        m_ip.interfaceDown(iface);
        if (m_dhcp)
            m_dhcp->stop();
    }

private:
    void dropAddress();

    IpStack m_ip;
    bool m_dhcpEnabled = false;
    std::unique_ptr<DhcpClient> m_dhcp;
    std::unique_ptr<DhcpServer> m_dhcpServer;
};

} // namespace sim
