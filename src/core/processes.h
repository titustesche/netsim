#pragma once

#include "core/ipstack.h"

namespace sim {

struct ProbeResult {
    // SendFailed: the device itself could not send (no address, no gateway, no route).
    enum Status { Reply, Timeout, Unreachable, TtlExpired, SendFailed };
    Status status = Timeout;
    Ipv4Address from; // who answered (unset for Timeout)
    Time rtt = 0;
    int ttl = 0; // TTL of the answering packet
    int sequence = 0;
};

// What a ping/traceroute needs from a device; lets the processes run on PCs and routers alike.
struct IpHost {
    IpStack *ip = nullptr; // null for devices without IP (switches)
    std::function<bool(Ipv4Packet)> send; // false: could not be sent
    Simulator *sim = nullptr;
};
IpHost ipHostOf(Device &device);

constexpr Time kProbeTimeout = 2 * kSec;

// Sends echo requests one after another. The process must be destroyed before its device.
class PingProcess {
public:
    PingProcess(IpHost host, Ipv4Address target, int count, Time timeout = kProbeTimeout,
                Time interval = 0);
    ~PingProcess();
    PingProcess(const PingProcess &) = delete;
    PingProcess &operator=(const PingProcess &) = delete;

    std::function<void(const ProbeResult &)> onProbe;
    std::function<void(int sent, int received, Time minRtt, Time maxRtt, Time avgRtt)> onFinished;

    void start();
    void cancel(); // reports statistics for what was sent so far
    bool finished() const { return m_finished; }

private:
    void sendNext();
    void failProbe(int sequence);
    void complete(ProbeResult result);
    void finish();

    IpHost m_host;
    Ipv4Address m_target;
    int m_count;
    Time m_timeout;
    Time m_interval;
    Simulator::OwnerId m_owner = 0;
    int m_listener = 0;
    quint16 m_icmpId = 0;
    int m_sent = 0;
    int m_received = 0;
    int m_awaiting = 0; // sequence number awaited, 0 = none
    Time m_sentAt = 0;
    Time m_min = 0, m_max = 0, m_total = 0;
    bool m_started = false;
    bool m_finished = false;
};

// Sends probes with increasing TTL and reports who answered at each hop.
class TracerouteProcess {
public:
    struct Hop {
        int ttl = 0;
        std::vector<ProbeResult> probes;
    };
    static constexpr int kProbesPerHop = 3;

    TracerouteProcess(IpHost host, Ipv4Address target, int maxHops = 30, Time timeout = kProbeTimeout);
    ~TracerouteProcess();
    TracerouteProcess(const TracerouteProcess &) = delete;
    TracerouteProcess &operator=(const TracerouteProcess &) = delete;

    std::function<void(const Hop &)> onHop;
    std::function<void(bool reached)> onFinished;

    void start();
    void cancel();
    bool finished() const { return m_finished; }

private:
    void sendProbe();
    void complete(ProbeResult result);
    void finish(bool reached);

    IpHost m_host;
    Ipv4Address m_target;
    int m_maxHops;
    Time m_timeout;
    Simulator::OwnerId m_owner = 0;
    int m_listener = 0;
    quint16 m_icmpId = 0;
    int m_sequence = 0;
    int m_awaiting = 0;
    Time m_sentAt = 0;
    Hop m_hop;
    bool m_started = false;
    bool m_finished = false;
};

} // namespace sim
