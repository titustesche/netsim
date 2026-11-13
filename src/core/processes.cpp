#include "core/processes.h"

#include "core/pc.h"
#include "core/router.h"

namespace sim {

IpHost ipHostOf(Device &device)
{
    IpHost host;
    host.sim = &device.sim();
    if (device.kind() == DeviceKind::Pc) {
        Pc *pc = static_cast<Pc *>(&device);
        host.ip = &pc->ip();
        host.send = [pc](Ipv4Packet packet) { return pc->sendPacket(std::move(packet)); };
    } else if (device.kind() == DeviceKind::Router) {
        Router *router = static_cast<Router *>(&device);
        host.ip = &router->ip();
        host.send = [router](Ipv4Packet packet) { return router->sendPacket(std::move(packet)); };
    }
    return host;
}

// Classifies an incoming ICMP packet against the probe (icmpId, sequence) being awaited.
static std::optional<ProbeResult> matchProbe(const Ipv4Packet &packet, quint16 icmpId, int sequence)
{
    ProbeResult result;
    result.from = packet.src;
    result.ttl = packet.ttl;
    result.sequence = sequence;
    const IcmpMessage &icmp = packet.icmp;
    if (icmp.type == IcmpMessage::EchoReply && icmp.id == icmpId && icmp.sequence == sequence) {
        result.status = ProbeResult::Reply;
        return result;
    }
    if (icmp.isError() && icmp.origId == icmpId && icmp.origSequence == sequence) {
        result.status = icmp.type == IcmpMessage::TimeExceeded ? ProbeResult::TtlExpired
                                                               : ProbeResult::Unreachable;
        return result;
    }
    return std::nullopt;
}

static Ipv4Packet makeProbe(IpStack &ip, Ipv4Address target, int ttl, quint16 icmpId, int sequence)
{
    Ipv4Packet packet;
    packet.dst = target;
    packet.ttl = ttl;
    packet.id = ip.nextPacketId();
    packet.icmp.type = IcmpMessage::EchoRequest;
    packet.icmp.id = icmpId;
    packet.icmp.sequence = quint16(sequence);
    return packet;
}

// ---- PingProcess ----

PingProcess::PingProcess(IpHost host, Ipv4Address target, int count, Time timeout, Time interval)
    : m_host(std::move(host)), m_target(target), m_count(count), m_timeout(timeout), m_interval(interval)
{
    m_owner = m_host.sim->newOwner();
}

PingProcess::~PingProcess()
{
    m_host.sim->cancelOwner(m_owner);
    if (m_host.ip && m_listener)
        m_host.ip->removeListener(m_listener);
}

void PingProcess::start()
{
    if (m_started)
        return;
    m_started = true;
    if (!m_host.ip || m_count <= 0) {
        finish();
        return;
    }
    m_icmpId = m_host.ip->allocateIcmpId();
    m_listener = m_host.ip->addListener([this](const Ipv4Packet &packet) {
        if (m_awaiting == 0)
            return;
        if (auto result = matchProbe(packet, m_icmpId, m_awaiting))
            complete(*result);
    });
    sendNext();
}

void PingProcess::sendNext()
{
    m_awaiting = ++m_sent;
    m_sentAt = m_host.sim->now();
    const int sequence = m_awaiting;
    m_host.sim->schedule(m_timeout, m_owner, [this, sequence] {
        if (m_awaiting == sequence) {
            ProbeResult result;
            result.sequence = sequence;
            complete(result);
        }
    });
    if (!m_host.send(makeProbe(*m_host.ip, m_target, m_host.ip->defaultTtl(), m_icmpId, sequence)))
        failProbe(sequence);
}

// Reports a probe that never left the device (asynchronously, like every other result).
void PingProcess::failProbe(int sequence)
{
    m_host.sim->schedule(0, m_owner, [this, sequence] {
        if (m_awaiting == sequence) {
            ProbeResult result;
            result.status = ProbeResult::SendFailed;
            result.sequence = sequence;
            complete(result);
        }
    });
}

void PingProcess::complete(ProbeResult result)
{
    m_awaiting = 0;
    m_host.sim->cancelOwner(m_owner); // the pending timeout
    if (result.status == ProbeResult::Reply) {
        result.rtt = m_host.sim->now() - m_sentAt;
        m_min = m_received == 0 ? result.rtt : qMin(m_min, result.rtt);
        m_max = qMax(m_max, result.rtt);
        m_total += result.rtt;
        ++m_received;
    }
    if (onProbe)
        onProbe(result);
    if (m_finished)
        return; // cancelled from within the callback
    if (m_sent >= m_count) {
        finish();
    } else {
        // A timed-out probe has already waited; only successful ones pause before the next.
        const Time pause = result.status == ProbeResult::Timeout ? 0 : m_interval;
        m_host.sim->schedule(pause, m_owner, [this] { sendNext(); });
    }
}

void PingProcess::cancel()
{
    if (m_finished)
        return;
    if (m_awaiting != 0)
        --m_sent; // the outstanding probe does not count as lost
    m_awaiting = 0;
    finish();
}

void PingProcess::finish()
{
    if (m_finished)
        return;
    m_finished = true;
    m_host.sim->cancelOwner(m_owner);
    if (m_host.ip && m_listener) {
        m_host.ip->removeListener(m_listener);
        m_listener = 0;
    }
    if (onFinished)
        onFinished(m_sent, m_received, m_min, m_max, m_received ? m_total / m_received : 0);
}

// ---- TracerouteProcess ----

TracerouteProcess::TracerouteProcess(IpHost host, Ipv4Address target, int maxHops, Time timeout)
    : m_host(std::move(host)), m_target(target), m_maxHops(maxHops), m_timeout(timeout)
{
    m_owner = m_host.sim->newOwner();
}

TracerouteProcess::~TracerouteProcess()
{
    m_host.sim->cancelOwner(m_owner);
    if (m_host.ip && m_listener)
        m_host.ip->removeListener(m_listener);
}

void TracerouteProcess::start()
{
    if (m_started)
        return;
    m_started = true;
    if (!m_host.ip || m_maxHops <= 0) {
        finish(false);
        return;
    }
    m_icmpId = m_host.ip->allocateIcmpId();
    m_listener = m_host.ip->addListener([this](const Ipv4Packet &packet) {
        if (m_awaiting == 0)
            return;
        if (auto result = matchProbe(packet, m_icmpId, m_awaiting))
            complete(*result);
    });
    m_hop.ttl = 1;
    sendProbe();
}

void TracerouteProcess::sendProbe()
{
    m_awaiting = ++m_sequence;
    m_sentAt = m_host.sim->now();
    const int sequence = m_awaiting;
    m_host.sim->schedule(m_timeout, m_owner, [this, sequence] {
        if (m_awaiting == sequence) {
            ProbeResult result;
            result.sequence = sequence;
            complete(result);
        }
    });
    if (!m_host.send(makeProbe(*m_host.ip, m_target, m_hop.ttl, m_icmpId, sequence))) {
        m_host.sim->schedule(0, m_owner, [this, sequence] {
            if (m_awaiting == sequence) {
                ProbeResult result;
                result.status = ProbeResult::SendFailed;
                result.sequence = sequence;
                complete(result);
            }
        });
    }
}

void TracerouteProcess::complete(ProbeResult result)
{
    m_awaiting = 0;
    m_host.sim->cancelOwner(m_owner);
    if (result.status != ProbeResult::Timeout && result.status != ProbeResult::SendFailed)
        result.rtt = m_host.sim->now() - m_sentAt;
    m_hop.probes.push_back(result);
    if (int(m_hop.probes.size()) < kProbesPerHop) {
        m_host.sim->schedule(0, m_owner, [this] { sendProbe(); });
        return;
    }
    bool reached = false;
    bool stop = false;
    for (const ProbeResult &probe : m_hop.probes) {
        if (probe.status == ProbeResult::Reply)
            reached = stop = true;
        if (probe.status == ProbeResult::Unreachable || probe.status == ProbeResult::SendFailed)
            stop = true;
    }
    const Hop hop = m_hop;
    if (onHop)
        onHop(hop);
    if (m_finished)
        return;
    if (stop || hop.ttl >= m_maxHops) {
        finish(reached);
        return;
    }
    m_hop = Hop();
    m_hop.ttl = hop.ttl + 1;
    m_host.sim->schedule(0, m_owner, [this] { sendProbe(); });
}

void TracerouteProcess::cancel()
{
    if (m_finished)
        return;
    m_awaiting = 0;
    finish(false);
}

void TracerouteProcess::finish(bool reached)
{
    if (m_finished)
        return;
    m_finished = true;
    m_host.sim->cancelOwner(m_owner);
    if (m_host.ip && m_listener) {
        m_host.ip->removeListener(m_listener);
        m_listener = 0;
    }
    if (onFinished)
        onFinished(reached);
}

} // namespace sim
