#pragma once

#include "core/bridge.h"
#include "core/router.h"

#include <QMap>

namespace sim {

// A switch: VLAN-aware bridging between its switchports, a VLAN database, and VLAN
// interfaces (its own layer 3 presence in a VLAN).
//
// A layer 3 switch (3560) can additionally turn ports into routed ports and route
// between its VLAN interfaces and routed ports once "ip routing" is on. A layer 2 switch
// (class Switch) uses a VLAN interface only as a management address.
class MultilayerSwitch : public Router, public BridgeHost {
public:
    MultilayerSwitch(Topology &topology, int id, const DeviceModel &model);

    bool isLayer3() const { return kind() == DeviceKind::MultilayerSwitch; }

    Bridge &bridge() { return m_bridge; }
    const Bridge &bridge() const { return m_bridge; }

    // ---- VLAN database (VLAN 1 always exists) ----
    const QMap<int, QString> &vlans() const { return m_vlans; }
    Result createVlan(int id, const QString &name = {});
    Result removeVlan(int id);
    static bool validVlanId(int id) { return id >= 1 && id <= 4094; }

    // ---- switchports ----
    Result setAccessVlan(Interface &port, int vlan); // creates the VLAN if needed, as IOS does
    void setTrunk(Interface &port, bool trunk);
    Result setNativeVlan(Interface &port, int vlan);
    void setAllowedVlans(Interface &port, const QSet<int> &vlans); // empty = all
    // Layer 3 switch only: routed port instead of a switchport.
    Result setSwitchport(Interface &port, bool switchport);
    Result setIpRouting(bool enabled);
    // The configuration says "no ip routing" (a Packet Tracer file may): shown and owned while
    // routing stays off, so that saving replaces it rather than adding "ip routing" next to it.
    bool noIpRoutingLine = false;

    // ---- VLAN interfaces ----
    Interface *vlanInterfaceFor(int vlan) const;
    // Creates "Vlan<n>". Vlan1 starts shut down, others enabled, as on IOS.
    Result createVlanInterface(int vlan, Interface **created = nullptr);
    void removeVlanInterface(int vlan);

    void receive(Interface &in, const EthernetFrame &frame) override;
    void linkStateChanged(Interface &iface) override;
    bool vlanInterfaceUp(const Interface &iface) const override;

    // BridgeHost
    bool vlanExists(int vlan) const override { return m_vlans.contains(vlan); }
    Interface *vlanInterface(int vlan) const override;
    void vlanInterfaceReceive(Interface &iface, const EthernetFrame &frame) override;

protected:
    void interfaceRemoved(Interface &iface) override;
    void sendFromVlanInterface(Interface &iface, const EthernetFrame &frame, TraceAction action) override;

private:
    Bridge m_bridge;
    QMap<int, QString> m_vlans;
};

} // namespace sim
