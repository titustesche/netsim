#pragma once

#include "core/bridge.h"

namespace sim {

// Layer 2 learning switch. No IP address, no VLANs yet.
class Switch : public Device {
public:
    static constexpr Time kAgeingTime = Bridge::kAgeingTime;
    using MacEntry = Bridge::Entry;

    Switch(Topology &topology, int id, const DeviceModel &model);

    std::vector<MacEntry> macTable() const { return m_bridge.table(); }
    void clearMacTable() { m_bridge.clear(); }

    void receive(Interface &in, const EthernetFrame &frame) override { m_bridge.receive(in, frame); }
    void linkStateChanged(Interface &iface) override;

private:
    Bridge m_bridge;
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

    QString ssid = "Default";
    QString wirelessKey; // empty = open network
    double range = 250;  // canvas units
    bool radioEnabled = true;

    void setWireless(const QString &ssid, const QString &key);
    void setRange(double range);
    void setRadioEnabled(bool enabled);
    Interface &wiredPort() const { return *interfaces().front(); }
    Interface *freeRadioPort() const;
    int clientCount() const;

    std::vector<Bridge::Entry> macTable() const { return m_bridge.table(); }
    void receive(Interface &in, const EthernetFrame &frame) override { m_bridge.receive(in, frame); }
    void linkStateChanged(Interface &iface) override;

private:
    Bridge m_bridge;
};

} // namespace sim
