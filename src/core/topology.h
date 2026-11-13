#pragma once

#include "core/device.h"

#include <functional>

namespace sim {

// A non-blocking hint about a likely configuration mistake.
struct Diagnostic {
    int deviceId = -1;
    QString message;
};

class Topology {
public:
    Topology();
    ~Topology();
    Topology(const Topology &) = delete;
    Topology &operator=(const Topology &) = delete;

    Simulator &sim() { return m_sim; }

    // Hostname is "PC<n>" / "Switch<n>" / "Router<n>" with the lowest unused n.
    Device *addDevice(DeviceKind kind, double x = 0, double y = 0);
    // Used when loading a file. Returns nullptr if the id is taken.
    Device *addDeviceWithId(DeviceKind kind, int id);
    Device *device(int id) const;
    const std::vector<std::unique_ptr<Device>> &devices() const { return m_devices; }
    void removeDevice(int id);

    Result connect(Interface &a, Interface &b);
    void removeLink(int id);
    Link *link(int id) const;
    const std::vector<std::unique_ptr<Link>> &links() const { return m_links; }

    void clear();

    // L3 interfaces (PC and router ports) in the same broadcast domain as `start`,
    // i.e. reachable through cables and switches. Excludes `start` itself.
    std::vector<Interface *> broadcastDomain(const Interface &start) const;
    std::vector<Diagnostic> diagnostics() const;

    // Fired when structure or configuration changes (not on packet activity).
    std::function<void()> onChanged;
    void notifyChanged();

    MacAddress allocateMac();

private:
    Simulator m_sim; // declared first: outlives devices and links
    std::vector<std::unique_ptr<Device>> m_devices;
    std::vector<std::unique_ptr<Link>> m_links;
    int m_lastDeviceId = 0;
    int m_lastLinkId = 0;
    quint64 m_lastMac = 0;
};

} // namespace sim
