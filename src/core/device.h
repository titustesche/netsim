#pragma once

#include "core/simulator.h"

#include <memory>
#include <vector>

namespace sim {

class Device;
class Topology;
class Interface;

enum class DeviceKind { Pc, Switch, Router };

// A cable between exactly two interfaces. In-flight frames are scheduled under
// `owner`, so removing the cable cancels them.
struct Link {
    int id = 0;
    Interface *a = nullptr;
    Interface *b = nullptr;
    Simulator::OwnerId owner = 0;
};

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

    Device *device = nullptr;
    Link *link = nullptr;
    // Frames sent from this interface that have not arrived yet. A cable carries a
    // bounded number at once, which keeps broadcast storms from growing without limit.
    int inFlight = 0;

    Interface *peer() const;
    // Operational state: enabled here, cabled, and enabled at the far end.
    bool isUp() const;
    // "Gi0/0", "Fa0/1"
    QString shortName() const;
};

class Device {
public:
    Device(Topology &topology, int id, DeviceKind kind);
    virtual ~Device();

    int id() const { return m_id; }
    DeviceKind kind() const { return m_kind; }
    Topology &topology() const { return m_topology; }
    Simulator &sim() const;
    Simulator::OwnerId owner() const { return m_owner; }

    QString hostname;
    double x = 0;
    double y = 0;

    const std::vector<std::unique_ptr<Interface>> &interfaces() const { return m_interfaces; }
    Interface *interface(const QString &name) const;
    Interface *firstFreeInterface() const;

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

private:
    Topology &m_topology;
    int m_id;
    DeviceKind m_kind;
    Simulator::OwnerId m_owner;
    std::vector<std::unique_ptr<Interface>> m_interfaces;
};

constexpr Time kLinkDelay = 1 * kMs;
constexpr int kMaxFramesInFlight = 32;

} // namespace sim
