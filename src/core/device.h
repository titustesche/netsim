#pragma once

#include "core/catalog.h"
#include "core/simulator.h"

#include <QSet>
#include <memory>
#include <vector>

namespace sim {

class Device;
class Topology;
class Interface;

class IpStack;

// Wireless is not a cable: such links are made and removed by the topology as
// computers come into range of an access point.
enum class CableType { CopperStraight, CopperCross, Fiber, Serial, Wireless };
QString cableTypeName(CableType type);        // "straight", "cross", "fiber", "serial" (file format)
QString cableTypeDisplayName(CableType type); // "straight-through", "crossover", "fibre", "serial"
std::optional<CableType> cableTypeFromName(const QString &name);
PortMedia cableMedia(CableType type);

// A cable between exactly two interfaces. In-flight frames are scheduled under
// `owner`, so removing the cable cancels them.
struct Link {
    int id = 0;
    Interface *a = nullptr;
    Interface *b = nullptr;
    Simulator::OwnerId owner = 0;
    CableType type = CableType::CopperStraight;
    // Whether this is the right cable for the two ports. A wrong cable can be plugged
    // in (straight-through where a crossover is needed) but the link stays down.
    bool compatible() const;
};

// The cable that makes a working link between two ports, or nullopt when their media
// differ (no cable fits both). Copper: like devices need a crossover, unlike devices
// a straight-through cable.
std::optional<CableType> autoCable(const Interface &a, const Interface &b);

enum class SwitchportMode { Access, Trunk };

class Interface {
public:
    QString name;
    MacAddress mac;
    bool adminUp = true;
    QString description;

    bool hasAddress = false;
    Ipv4Address address;
    int prefix = 0;
    Ipv4Network network() const { return Ipv4Network(address, prefix); }

    PortMedia media = PortMedia::Copper;
    // Copper pinout: switches and hubs are MDI-X, hosts and routers MDI.
    bool mdix = false;
    // Layer 2 port of a switch (bridged, no IP address).
    bool switchport = false;
    // Switchports: an access port belongs to one VLAN; a trunk carries many, tagged
    // with 802.1Q except for its native VLAN.
    SwitchportMode mode = SwitchportMode::Access;
    int accessVlan = 1;
    int nativeVlan = 1;
    QSet<int> allowedVlans; // trunks; empty = all VLANs
    bool carriesVlan(int vlan) const;

    // Virtual interfaces have no cable of their own:
    //  - a subinterface (parent set) sends and receives frames of one VLAN on its
    //    parent's cable ("router on a stick");
    //  - a VLAN interface (svi > 0) is the switch's own layer 3 presence in a VLAN.
    Interface *parent = nullptr;
    int dot1q = 0;          // subinterface: its VLAN (0 = not configured yet)
    bool dot1qNative = false;
    int svi = 0;
    bool isVirtual() const { return parent != nullptr || svi > 0; }
    // Module slot this port belongs to (index into the model's moduleSlots), or -1 for a
    // built-in port.
    int slot = -1;
    // A port NetSim adds for its own simulation (an access point's association ports): not
    // one of the model's ports, never written to a file.
    bool internal = false;
    quint32 clockRate = 0; // serial ports; informational
    // DHCP relay ("ip helper-address"): broadcasts from clients on this interface are
    // passed on to this server.
    bool hasHelper = false;
    Ipv4Address helperAddress;
    // Wireless ports: the network to join (client) or offered (access point).
    QString ssid;
    QString wirelessKey;

    Device *device = nullptr;
    Link *link = nullptr;
    // Frames sent from this interface that have not arrived yet. A cable carries a
    // bounded number at once, which keeps broadcast storms from growing without limit.
    int inFlight = 0;

    Interface *peer() const;
    // Operational state: enabled here, cabled with the right cable, enabled at the far end.
    bool isUp() const;
    // Forwards frames at layer 2 (switch, hub, or switchport of a multilayer switch).
    bool isBridging() const;
    // "Gi0/0", "Fa0/1"
    QString shortName() const;
};

class Device {
public:
    Device(Topology &topology, int id, const DeviceModel &model);
    virtual ~Device();

    int id() const { return m_id; }
    DeviceKind kind() const { return m_model.kind; }
    const DeviceModel &model() const { return m_model; }
    Topology &topology() const { return m_topology; }
    Simulator &sim() const;
    Simulator::OwnerId owner() const { return m_owner; }

    QString name;     // label on the canvas: any text, need not be unique
    QString hostname; // IOS hostname (`hostname` line of the config)
    double x = 0;
    double y = 0;

    const std::vector<std::unique_ptr<Interface>> &interfaces() const { return m_interfaces; }
    Interface *interface(const QString &name) const;
    Interface *firstFreeInterface() const;

    // The IP side of the device, if it has one (PCs, routers, multilayer switches).
    virtual IpStack *ipStack() { return nullptr; }
    // Called after anything in the topology changed (not for packet activity).
    virtual void topologyChanged() {}
    // Operational state of a VLAN interface (decided by the switch that owns it).
    virtual bool vlanInterfaceUp(const Interface &) const { return false; }

    // Slot-in modules: slot index (into the model's moduleSlots) -> module id. Changing a
    // module removes the old module's ports (the topology unplugs their cables first).
    const std::vector<QString> &modules() const { return m_modules; }
    QString moduleInSlot(int slotIndex) const;
    // Replaces the module in a slot ("" empties it). Ports must already be uncabled.
    Result setModuleUncabled(int slotIndex, const QString &moduleId);
    // Whether a module slot may be left empty (a computer always needs its network card).
    virtual bool slotMayBeEmpty(int) const { return true; }

    // Puts a frame on the cable attached to `out`. Records a trace entry; a frame sent on
    // an interface that is not up is dropped with reason "interface down".
    void send(Interface &out, const EthernetFrame &frame, TraceAction action = TraceAction::Sent);
    virtual void receive(Interface &in, const EthernetFrame &frame) = 0;
    // Called when the operational state of one of this device's interfaces may have changed.
    virtual void linkStateChanged(Interface &) {}

    void setAdminUp(Interface &iface, bool up);

    void traceEvent(Interface *iface, TraceAction action, const EthernetFrame &frame,
                    const QString &reason = {}, int linkId = -1);

protected:
    Interface &addInterface(const QString &name, bool adminUp);
    // Inserts a (virtual) interface after `after`, or at the end.
    Interface &insertInterface(std::unique_ptr<Interface> iface, const Interface *after = nullptr);
    void removeInterface(Interface &iface);
    // Sends a frame from a VLAN interface. Devices without VLAN interfaces never get here.
    virtual void sendFromVlanInterface(Interface &, const EthernetFrame &, TraceAction) {}
    // Creates the model's built-in ports and fits its default modules. Called by subclass
    // constructors; ports a module adds later get the same settings.
    void createModelPorts(bool adminUp, bool mdix, bool switchport = false);
    // A port is about to be destroyed: drop every reference to it.
    virtual void interfaceRemoved(Interface &) {}

private:
    Topology &m_topology;
    int m_id;
    const DeviceModel &m_model;
    std::vector<QString> m_modules; // per slot index
    bool m_portsUp = false;
    bool m_mdix = false;
    bool m_switchport = false;
    Simulator::OwnerId m_owner;
    std::vector<std::unique_ptr<Interface>> m_interfaces;
};

constexpr Time kLinkDelay = 1 * kMs;
constexpr int kMaxFramesInFlight = 32;

} // namespace sim
