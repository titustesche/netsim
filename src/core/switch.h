#pragma once

#include "core/multilayerswitch.h"

namespace sim {

// Layer 2 switch: VLANs and trunks, and a VLAN interface for management, but no
// routing and no routed ports.
class Switch : public MultilayerSwitch {
public:
    static constexpr Time kAgeingTime = Bridge::kAgeingTime;
    using MacEntry = Bridge::Entry;

    Switch(Topology &topology, int id, const DeviceModel &model) : MultilayerSwitch(topology, id, model) {}

    std::vector<MacEntry> macTable() const { return bridge().table(); }
    void clearMacTable() { bridge().clear(); }
};

// Layer 1 repeater: every frame goes out of every other port, nothing is learned.
class Hub : public Device {
public:
    Hub(Topology &topology, int id, const DeviceModel &model);
    void receive(Interface &in, const EthernetFrame &frame) override;
};

// Wireless access point: bridges its wired port and the computers associated with its
// radio. Each association occupies one of the radio's ports; the topology makes and
// breaks those links as computers move in and out of range.
class AccessPoint : public Device {
public:
    AccessPoint(Topology &topology, int id, const DeviceModel &model);

    QString ssid = "Default"; // Packet Tracer's: its access points' WIRELESS_SERVER in the library files, open
    QString wirelessKey; // empty = open network
    double range = 250;  // canvas units
    bool radioEnabled = true;

    void setWireless(const QString &ssid, const QString &key);
    void setRange(double range);
    void setRadioEnabled(bool enabled);
    static constexpr int kRadioPorts = 16;

    // Its slot is never empty and module ports go before the internal radio ports.
    Interface &wiredPort() const { return *interfaces().front(); }
    Interface *freeRadioPort() const;
    int clientCount() const;

    std::vector<Bridge::Entry> macTable() const { return m_bridge.table(); }
    void receive(Interface &in, const EthernetFrame &frame) override { m_bridge.receive(in, frame); }
    bool slotMayBeEmpty(int) const override { return false; } // its wired port
    void linkStateChanged(Interface &iface) override;

private:
    Bridge m_bridge;
};

} // namespace sim
