#pragma once

#include <QSet>
#include <QString>
#include <QStringList>
#include <vector>

namespace sim {

class Device;

// One block of a running configuration: the global lines (header ""), or a block such as
// "interface FastEthernet0/0" or "ip dhcp pool LAN" with its indented lines.
struct ConfigBlock {
    QString header;
    QStringList lines;
    bool operator==(const ConfigBlock &other) const { return header == other.header && lines == other.lines; }
    bool operator!=(const ConfigBlock &other) const { return !(*this == other); }
};

// The configuration lines NetSim generates for a router or switch: owned lines only (no kept
// extraConfig, no ports NetSim does not simulate), in IOS order. The global block comes first.
// Empty for devices without an IOS configuration (computers, hubs, placeholders, ...).
std::vector<ConfigBlock> ownedRunningConfig(const Device &device);
// The whole running configuration as `show running-config` prints it: owned lines plus the
// kept lines NetSim does not simulate.
QString runningConfigText(const Device &device);
// "10,20,30-32" from a set of VLAN numbers.
QString vlanList(const QSet<int> &vlans);

} // namespace sim
