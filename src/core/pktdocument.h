#pragma once

#include "core/ptxml.h"
#include "core/runningconfig.h"

#include <QHash>
#include <QMap>
#include <QString>
#include <memory>
#include <vector>

namespace sim {

// A cable's identity in a Packet Tracer file: LINK/CABLE FROM, its PORT, TO, its PORT.
struct PtLinkKey {
    QString fromRef, fromPort, toRef, toPort;
    bool operator==(const PtLinkKey &other) const;
    bool operator!=(const PtLinkKey &other) const { return !(*this == other); }
};

class Device;
struct Link;

// NetSim shows Packet Tracer's layout spread out: its positions are Packet Tracer's times this.
inline constexpr double kPositionScale = 1.5;

// The values NetSim owns in a port: what it configures, never what the simulation produces.
struct OwnedPort {
    QString name;
    QString ip, subnet, gateway; // "" = none; a DHCP computer's are always ""
    bool dhcp = false;
    bool power = true; // not shut down
    QString description;
    bool clockRateSet = false;
    quint32 clockRate = 0;
};

// The values NetSim owns in a device. The writer compares them with the ones taken at import
// and writes only what differs. Positions are NetSim's (Packet Tracer's x 1.5).
struct OwnedState {
    QString name, hostname; // hostname: IOS devices only
    double x = 0, y = 0;
    std::vector<OwnedPort> ports;
    std::vector<ConfigBlock> config;
    QMap<int, QString> vlans; // without 1 and 1002-1005
    QString ssid, wirelessKey, wirelessAuth;
    // The module in each slot as NetSim has it ("" = empty). A module NetSim does not simulate
    // leaves its slot empty here (or keeps the card a slot cannot do without), so this is
    // compared with itself, not with the file.
    std::vector<QString> modules;
};

// The values NetSim owns in a cable.
struct OwnedLink {
    PtLinkKey key;
    QString medium, cableType; // LINK/TYPE, CABLE/TYPE ("" for a serial cable, which has none)
};

// A cable's medium and cable type as Packet Tracer names them; the key is the caller's to fill.
// A placeholder cable keeps the file's; wireless links are no cables (both empty).
OwnedLink ownedLink(const Link &link);

// A device's configured values: a computer that gets its address by DHCP has no address here;
// link state, leases and tables never appear. Placeholders own only their name and position.
OwnedState ownedState(const Device &device);

// A Packet Tracer file NetSim opened: the whole decoded document, kept so that saving can
// write NetSim's edits into it and leave everything else as it was, and the mapping from
// NetSim's devices and cables to their elements.
class PktDocument {
public:
    std::unique_ptr<ptxml::Element> root;
    int majorVersion = 0;               // from VERSION ("9.0.1.0858" -> 9)
    QHash<int, QString> deviceRef;      // NetSim device id -> SAVE_REF_ID
    QHash<int, PtLinkKey> linkKey;      // NetSim link id -> LINK identity
    QHash<int, OwnedState> snapshot;    // NetSim device id -> owned values as imported
    QHash<int, OwnedLink> linkSnapshot; // NetSim link id -> owned cable values as imported

    // The DEVICE whose ENGINE/SAVE_REF_ID is `ref`, or null.
    ptxml::Element *device(const QString &ref) const;
    // The LINK with that identity, or null.
    ptxml::Element *link(const PtLinkKey &key) const;
    std::unique_ptr<PktDocument> clone() const;
};

} // namespace sim
