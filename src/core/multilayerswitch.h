#pragma once

#include "core/bridge.h"
#include "core/router.h"

namespace sim {

// Layer 3 switch. Every port starts as a switchport (bridged with the others); a port
// turned into a routed port ("no switchport") takes an IP address and is routed once
// "ip routing" is on. Without VLANs there are no SVIs, so switchports are layer 2 only.
class MultilayerSwitch : public Router {
public:
    MultilayerSwitch(Topology &topology, int id, const DeviceModel &model);

    Bridge &bridge() { return m_bridge; }
    const Bridge &bridge() const { return m_bridge; }

    void setSwitchport(Interface &iface, bool switchport);
    void setIpRouting(bool enabled);

    void receive(Interface &in, const EthernetFrame &frame) override;
    void linkStateChanged(Interface &iface) override;

protected:
    bool modulePortAdminUp() const override { return true; }
    void interfaceRemoved(Interface &iface) override;

private:
    Bridge m_bridge;
};

} // namespace sim
