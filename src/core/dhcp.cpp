#include "core/dhcp.h"

#include "core/pc.h"
#include "core/topology.h"

#include <algorithm>

namespace sim {

// ---------------- server ----------------

DhcpServer::DhcpServer(Device &device, IpStack &ip) : m_device(device), m_ip(ip) {}

DhcpPool *DhcpServer::pool(const QString &name)
{
    for (DhcpPool &p : m_pools) {
        if (p.name.compare(name, Qt::CaseInsensitive) == 0)
            return &p;
    }
    return nullptr;
}

DhcpPool &DhcpServer::addPool(const QString &name)
{
    if (DhcpPool *existing = pool(name))
        return *existing;
    DhcpPool created;
    created.name = name;
    m_pools.push_back(created);
    m_device.topology().notifyChanged();
    return m_pools.back();
}

bool DhcpServer::removePool(const QString &name)
{
    const auto it = std::find_if(m_pools.begin(), m_pools.end(),
                                 [&](const DhcpPool &p) { return p.name.compare(name, Qt::CaseInsensitive) == 0; });
    if (it == m_pools.end())
        return false;
    const QString removed = it->name;
    m_pools.erase(it);
    m_bindings.erase(std::remove_if(m_bindings.begin(), m_bindings.end(),
                                    [&](const DhcpBinding &b) { return b.pool == removed; }),
                     m_bindings.end());
    m_device.topology().notifyChanged();
    return true;
}

Result DhcpServer::setPoolNetwork(const QString &name, Ipv4Network network)
{
    DhcpPool *p = pool(name);
    if (!p)
        return Result::fail("Unknown pool");
    if (network.prefix() < 8 || network.prefix() > 30)
        return Result::fail("A pool network needs a mask between /8 and /30");
    for (const DhcpPool &other : m_pools) {
        if (&other != p && other.hasNetwork && other.network.overlaps(network))
            return Result::fail(QString("%1 overlaps with pool %2").arg(network.toString(), other.name));
    }
    if (p->hasNetwork && p->network == network)
        return Result::success(); // nothing changes: the leases stay valid
    p->hasNetwork = true;
    p->network = network;
    // Leases from the old network are worthless.
    m_bindings.erase(std::remove_if(m_bindings.begin(), m_bindings.end(),
                                    [&](const DhcpBinding &b) { return b.pool == p->name; }),
                     m_bindings.end());
    m_device.topology().notifyChanged();
    return Result::success();
}

Result DhcpServer::setPoolRouter(const QString &name, std::optional<Ipv4Address> router)
{
    DhcpPool *p = pool(name);
    if (!p)
        return Result::fail("Unknown pool");
    p->defaultRouter = router.value_or(Ipv4Address());
    m_device.topology().notifyChanged();
    return Result::success();
}

Result DhcpServer::setPoolDns(const QString &name, std::optional<Ipv4Address> dns)
{
    DhcpPool *p = pool(name);
    if (!p)
        return Result::fail("Unknown pool");
    p->dnsServer = dns.value_or(Ipv4Address());
    m_device.topology().notifyChanged();
    return Result::success();
}

Result DhcpServer::addExcluded(Ipv4Address low, Ipv4Address high)
{
    if (high < low)
        return Result::fail("The range must run from the lower to the higher address");
    for (const Range &r : m_excluded) {
        if (r.low == low && r.high == high)
            return Result::success();
    }
    m_excluded.push_back({low, high});
    m_device.topology().notifyChanged();
    return Result::success();
}

bool DhcpServer::removeExcluded(Ipv4Address low, Ipv4Address high)
{
    const auto it = std::find_if(m_excluded.begin(), m_excluded.end(),
                                 [&](const Range &r) { return r.low == low && r.high == high; });
    if (it == m_excluded.end())
        return false;
    m_excluded.erase(it);
    m_device.topology().notifyChanged();
    return true;
}

const DhcpPool *DhcpServer::poolFor(Ipv4Address anchor) const
{
    for (const DhcpPool &p : m_pools) {
        if (p.hasNetwork && p.network.contains(anchor))
            return &p;
    }
    return nullptr;
}

std::optional<Ipv4Address> DhcpServer::allocate(const DhcpPool &pool, MacAddress mac)
{
    for (const DhcpBinding &b : m_bindings) {
        if (b.mac == mac && b.pool == pool.name)
            return b.address; // the same computer keeps its address
    }
    const quint32 last = pool.network.lastHost().value();
    for (quint32 v = pool.network.firstHost().value(); v <= last; ++v) {
        const Ipv4Address candidate(v);
        if (candidate == pool.defaultRouter || m_ip.isLocalAddress(candidate))
            continue;
        if (std::any_of(m_excluded.begin(), m_excluded.end(),
                        [&](const Range &r) { return !(candidate < r.low) && !(r.high < candidate); }))
            continue;
        if (std::any_of(m_bindings.begin(), m_bindings.end(), [&](const DhcpBinding &b) { return b.address == candidate; }))
            continue;
        m_bindings.push_back({candidate, mac, pool.name});
        return candidate;
    }
    return std::nullopt; // pool exhausted
}

void DhcpServer::handle(Interface *in, const Ipv4Packet &packet)
{
    if (!packet.dhcp || !packet.dhcp->fromClient())
        return;
    const DhcpMessage &request = *packet.dhcp;

    if (request.type == DhcpMessage::Release) {
        m_bindings.erase(std::remove_if(m_bindings.begin(), m_bindings.end(),
                                        [&](const DhcpBinding &b) { return b.mac == request.clientMac; }),
                         m_bindings.end());
        return;
    }

    // Which network is the client on? The relay agent's address, or our own interface's.
    Ipv4Address anchor = request.relayAddress;
    if (anchor.isNull()) {
        if (!in || !in->hasAddress)
            return;
        anchor = in->address;
    }
    const DhcpPool *pool = poolFor(anchor);
    if (!pool)
        return; // not ours to answer

    DhcpMessage answer;
    answer.transactionId = request.transactionId;
    answer.clientMac = request.clientMac;
    answer.relayAddress = request.relayAddress;
    answer.prefix = pool->network.prefix();
    answer.gateway = pool->defaultRouter;
    answer.dnsServer = pool->dnsServer;
    answer.serverAddress = in && in->hasAddress ? in->address : packet.dst;

    if (request.type == DhcpMessage::Discover) {
        const auto address = allocate(*pool, request.clientMac);
        if (!address)
            return;
        answer.type = DhcpMessage::Offer;
        answer.yourAddress = *address;
    } else { // Request
        if (!request.serverAddress.isNull() && !m_ip.isLocalAddress(request.serverAddress)) {
            // The client chose another server: forget what we offered.
            m_bindings.erase(std::remove_if(m_bindings.begin(), m_bindings.end(),
                                            [&](const DhcpBinding &b) { return b.mac == request.clientMac; }),
                             m_bindings.end());
            return;
        }
        const auto address = allocate(*pool, request.clientMac);
        const bool granted = address && *address == request.requestedAddress;
        answer.type = granted ? DhcpMessage::Ack : DhcpMessage::Nak;
        if (granted)
            answer.yourAddress = *address;
    }
    reply(in, request, answer);
}

void DhcpServer::reply(Interface *in, const DhcpMessage &request, DhcpMessage answer)
{
    Ipv4Packet packet;
    packet.protocol = Ipv4Packet::Udp;
    packet.ttl = m_ip.defaultTtl();
    packet.id = m_ip.nextPacketId();
    packet.srcPort = kDhcpServerPort;
    packet.src = answer.serverAddress;
    packet.dhcp = answer;
    if (!request.relayAddress.isNull()) {
        // Back to the relay agent, which broadcasts it on the client's network.
        packet.dst = request.relayAddress;
        packet.dstPort = kDhcpServerPort;
        if (m_ip.originate)
            m_ip.originate(packet);
    } else if (in) {
        // The client has no address yet: answer by broadcast.
        packet.dst = Ipv4Address(0xFFFFFFFFu);
        packet.dstPort = kDhcpClientPort;
        m_ip.sendBroadcast(*in, packet);
    }
}

// ---------------- client ----------------

DhcpClient::DhcpClient(Pc &pc) : m_pc(pc), m_owner(pc.sim().newOwner())
{
    m_pc.ip().setUdpHandler(kDhcpClientPort, [this](Interface *, const Ipv4Packet &packet) { handle(packet); });
}

DhcpClient::~DhcpClient()
{
    m_pc.sim().cancelOwner(m_owner);
}

void DhcpClient::setState(State state)
{
    m_state = state;
}

Ipv4Packet DhcpClient::makePacket(DhcpMessage message) const
{
    message.transactionId = m_transaction;
    message.clientMac = m_pc.nic().mac;
    Ipv4Packet packet;
    packet.protocol = Ipv4Packet::Udp;
    packet.ttl = m_pc.ip().defaultTtl();
    packet.id = m_pc.ip().nextPacketId();
    packet.src = Ipv4Address(); // 0.0.0.0: no address yet
    packet.dst = Ipv4Address(0xFFFFFFFFu);
    packet.srcPort = kDhcpClientPort;
    packet.dstPort = kDhcpServerPort;
    packet.dhcp = message;
    return packet;
}

void DhcpClient::start()
{
    m_pc.sim().cancelOwner(m_owner);
    m_attempt = 0;
    m_server = m_dns = Ipv4Address();
    if (!m_pc.nic().isUp()) {
        setState(Idle); // will start when the link comes up
        return;
    }
    sendDiscover();
}

void DhcpClient::sendDiscover()
{
    ++m_attempt;
    // Deterministic and unique per computer and attempt.
    m_transaction = quint32(m_pc.id()) * 1000u + quint32(m_attempt) + quint32(m_pc.sim().now() & 0xFFFF) * 100000u;
    setState(Discovering);
    DhcpMessage discover;
    discover.type = DhcpMessage::Discover;
    m_pc.ip().sendBroadcast(m_pc.nic(), makePacket(discover));
    m_pc.sim().schedule(kTimeout, m_owner, [this] {
        if (m_state == Bound)
            return;
        if (m_attempt < kAttempts)
            sendDiscover();
        else
            fail();
    });
}

void DhcpClient::handle(const Ipv4Packet &packet)
{
    if (!packet.dhcp || packet.dhcp->fromClient())
        return;
    const DhcpMessage &message = *packet.dhcp;
    if (message.transactionId != m_transaction || message.clientMac != m_pc.nic().mac)
        return; // someone else's exchange

    if (message.type == DhcpMessage::Offer && m_state == Discovering) {
        setState(Requesting);
        DhcpMessage request;
        request.type = DhcpMessage::Request;
        request.requestedAddress = message.yourAddress;
        request.serverAddress = message.serverAddress;
        m_pc.ip().sendBroadcast(m_pc.nic(), makePacket(request));
    } else if (message.type == DhcpMessage::Ack && m_state == Requesting) {
        m_pc.sim().cancelOwner(m_owner);
        m_server = message.serverAddress;
        m_dns = message.dnsServer;
        setState(Bound);
        m_pc.applyLease(message.yourAddress, message.prefix,
                        message.gateway.isNull() ? std::nullopt : std::optional<Ipv4Address>(message.gateway));
    } else if (message.type == DhcpMessage::Nak && m_state == Requesting) {
        setState(Discovering); // the pending timeout starts over with a new Discover
    }
}

void DhcpClient::fail()
{
    setState(Failed);
    // Automatic private address (APIPA), derived from the MAC so it is stable.
    const quint64 mac = m_pc.nic().mac.value();
    const quint32 third = quint32((mac >> 8) & 0xFF);
    const quint32 fourth = qBound<quint32>(1, quint32(mac & 0xFF), 254);
    m_pc.applyLease(Ipv4Address(0xA9FE0000u | (third << 8) | fourth), 16, std::nullopt);
}

void DhcpClient::release()
{
    m_pc.sim().cancelOwner(m_owner);
    const bool tellServer = m_state == Bound && !m_server.isNull();
    if (tellServer) {
        DhcpMessage message;
        message.type = DhcpMessage::Release;
        Ipv4Packet packet = makePacket(message);
        packet.src = m_pc.nic().address;
        packet.dst = m_server;
        m_pc.sendPacket(packet);
    }
    setState(Idle);
    m_server = m_dns = Ipv4Address();
    // The Release may still be waiting for ARP, which needs the address: give it up a moment later.
    if (tellServer)
        m_pc.sim().schedule(kReleaseDelay, m_owner, [this] { m_pc.leaseEnded(); });
    else
        m_pc.leaseEnded();
}

void DhcpClient::stop()
{
    m_pc.sim().cancelOwner(m_owner);
    setState(Idle);
    m_server = m_dns = Ipv4Address();
}

} // namespace sim
