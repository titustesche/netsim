#pragma once

#include "core/device.h"

#include <functional>
#include <optional>
#include <utility>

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

    // Hostname is the model's prefix ("PC", "Router", ...) plus the lowest unused number.
    Device *addDevice(const DeviceModel &model, double x = 0, double y = 0);
    // Convenience: the default model of a kind.
    Device *addDevice(DeviceKind kind, double x = 0, double y = 0);
    // Used when loading a file. Returns nullptr if the id is taken.
    Device *addDeviceWithId(const DeviceModel &model, int id);
    Device *device(int id) const;
    const std::vector<std::unique_ptr<Device>> &devices() const { return m_devices; }
    void removeDevice(int id);

    // Cables two ports. Without a type the right cable is chosen automatically. A cable
    // whose connector does not fit a port is refused; a copper cable of the wrong kind
    // (straight-through vs crossover) is accepted but the link stays down.
    Result connect(Interface &a, Interface &b, std::optional<CableType> type = std::nullopt);
    // Replaces the cable of an existing link (nullopt = choose automatically).
    Result setLinkCable(int id, std::optional<CableType> type);
    void removeLink(int id);
    // First pair of free ports that `type` (or, without a type, any one cable) can join.
    // On failure `error` says what is missing.
    std::optional<std::pair<Interface *, Interface *>> freePortPair(const Device &a, const Device &b,
                                                                    std::optional<CableType> type,
                                                                    QString *error = nullptr) const;
    // Puts a module into a device's slot ("" removes it), unplugging cables on the old module.
    Result setModule(Device &device, int slotIndex, const QString &moduleId);
    Link *link(int id) const;
    const std::vector<std::unique_ptr<Link>> &links() const { return m_links; }

    void clear();

    // Wireless: associates every wireless network card with the nearest access point in
    // range that offers its SSID (and key), and drops associations that no longer hold.
    // Runs on every change; call positionsChanged() after moving devices.
    void positionsChanged();

    // L3 interfaces (PC and router ports) in the same broadcast domain as `start`,
    // i.e. reachable through cables and switches. Excludes `start` itself.
    std::vector<Interface *> broadcastDomain(const Interface &start) const;
    std::vector<Diagnostic> diagnostics() const;

    // Fired when structure or configuration changes (not on packet activity).
    std::function<void()> onChanged;
    void notifyChanged();
    // Fired when a device changed its own state (a DHCP lease arriving): something to
    // show, but not an edit of the network. Falls back to onChanged when unset.
    std::function<void()> onRuntimeChanged;
    void notifyQuietly();

    MacAddress allocateMac();

private:
    Result connectPorts(Interface &a, Interface &b, CableType type);
    bool updateWireless();
    bool m_notifying = false;

    Simulator m_sim; // declared first: outlives devices and links
    std::vector<std::unique_ptr<Device>> m_devices;
    std::vector<std::unique_ptr<Link>> m_links;
    int m_lastDeviceId = 0;
    int m_lastLinkId = 0;
    quint64 m_lastMac = 0;
};

} // namespace sim
