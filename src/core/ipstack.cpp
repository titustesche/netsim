#include "core/ipstack.h"

#include <algorithm>

namespace sim {

IpStack::IpStack(Device &device, int defaultTtl) : m_device(device), m_defaultTtl(defaultTtl) {}

std::vector<IpStack::ArpEntry> IpStack::arpTable() const
{
    std::vector<ArpEntry> entries(m_arp.begin(), m_arp.end());
    std::sort(entries.begin(), entries.end(), [](const ArpEntry &a, const ArpEntry &b) { return a.ip < b.ip; });
    return entries;
}

void IpStack::clearArp()
{
    m_arp.clear();
}

bool IpStack::isLocalAddress(Ipv4Address address) const
{
    for (const auto &iface : m_device.interfaces()) {
        if (iface->hasAddress && iface->address == address)
            return true;
    }
    return false;
}

void IpStack::interfaceDown(Interface &iface)
{
    for (auto it = m_arp.begin(); it != m_arp.end();) {
        if (it->iface == &iface)
            it = m_arp.erase(it);
        else
            ++it;
    }
    for (auto it = m_pending.begin(); it != m_pending.end();) {
        if (it.key().iface == &iface)
            it = m_pending.erase(it);
        else
            ++it;
    }
}

int IpStack::addListener(IcmpListener listener)
{
    m_listeners.insert(++m_lastListener, std::move(listener));
    return m_lastListener;
}

void IpStack::removeListener(int id)
{
    m_listeners.remove(id);
}

void IpStack::sendVia(Interface &out, Ipv4Address nextHop, const Ipv4Packet &packet, TraceAction action)
{
    EthernetFrame frame;
    frame.src = out.mac;
    frame.payload = packet;

    if (!out.isUp()) {
        m_device.traceEvent(&out, TraceAction::Dropped, frame, "interface down");
        return;
    }
    if (out.media == PortMedia::Serial) {
        frame.dst = out.peer()->mac; // point-to-point: whoever is at the other end
        m_device.send(out, frame, action);
        return;
    }
    const auto known = m_arp.constFind(nextHop);
    if (known != m_arp.constEnd() && known->iface == &out) {
        frame.dst = known->mac;
        m_device.send(out, frame, action);
        return;
    }

    const PendingKey key{&out, nextHop};
    PendingQueue &queue = m_pending[key];
    queue.packets.push_back({packet, action});
    if (queue.packets.size() > 1)
        return; // a request for this neighbour is already outstanding

    queue.token = ++m_lastToken;
    const quint64 token = queue.token;

    EthernetFrame request;
    request.src = out.mac;
    request.dst = MacAddress::broadcast();
    ArpPacket arp;
    arp.op = ArpPacket::Request;
    arp.senderMac = out.mac;
    arp.senderIp = out.address;
    arp.targetIp = nextHop;
    request.payload = arp;
    m_device.send(out, request);

    Interface *outPtr = &out;
    m_device.sim().schedule(kArpTimeout, m_device.owner(), [this, key, token, outPtr] {
        const auto it = m_pending.find(key);
        if (it == m_pending.end() || it->token != token)
            return;
        const std::vector<Pending> packets = it->packets;
        m_pending.erase(it);
        for (const Pending &pending : packets) {
            EthernetFrame dropped;
            dropped.src = outPtr->mac;
            dropped.payload = pending.packet;
            m_device.traceEvent(outPtr, TraceAction::Dropped, dropped, "ARP timeout");
        }
    });
}

void IpStack::learn(Interface &iface, Ipv4Address ip, MacAddress mac)
{
    m_arp[ip] = {ip, mac, &iface};
}

void IpStack::handleArp(Interface &in, const EthernetFrame &frame, const ArpPacket &arp)
{
    if (!in.hasAddress || arp.targetIp != in.address) {
        m_device.traceEvent(&in, TraceAction::Dropped, frame, "ARP for another host");
        return;
    }
    m_device.traceEvent(&in, TraceAction::Received, frame);
    learn(in, arp.senderIp, arp.senderMac);

    if (arp.op == ArpPacket::Request) {
        EthernetFrame reply;
        reply.src = in.mac;
        reply.dst = arp.senderMac;
        ArpPacket answer;
        answer.op = ArpPacket::Reply;
        answer.senderMac = in.mac;
        answer.senderIp = in.address;
        answer.targetMac = arp.senderMac;
        answer.targetIp = arp.senderIp;
        reply.payload = answer;
        m_device.send(in, reply);
    }

    // Either kind of ARP tells us the sender's MAC: release anything waiting for it.
    const auto it = m_pending.find(PendingKey{&in, arp.senderIp});
    if (it != m_pending.end()) {
        const std::vector<Pending> packets = it->packets;
        m_pending.erase(it);
        for (const Pending &pending : packets)
            sendVia(in, arp.senderIp, pending.packet, pending.action);
    }
}

bool IpStack::handleFrame(Interface &in, const EthernetFrame &frame)
{
    if (frame.dst != in.mac && !frame.dst.isBroadcast()) {
        m_device.traceEvent(&in, TraceAction::Dropped, frame, "not for this device");
        return true;
    }
    if (const ArpPacket *arp = frame.arp()) {
        handleArp(in, frame, *arp);
        return true;
    }
    const Ipv4Packet &packet = *frame.ip();
    // Broadcasts are for everyone on the network and are never forwarded.
    const bool broadcast = packet.isLimitedBroadcast()
        || (in.hasAddress && in.prefix < 31 && packet.dst == in.network().broadcast());
    if (!broadcast && !isLocalAddress(packet.dst))
        return false;
    m_device.traceEvent(&in, TraceAction::Received, frame);
    if (!broadcast || packet.protocol == Ipv4Packet::Udp) // nobody answers a broadcast ping
        deliverLocal(&in, packet);
    return true;
}

void IpStack::sendBroadcast(Interface &out, const Ipv4Packet &packet)
{
    EthernetFrame frame;
    frame.src = out.mac;
    frame.dst = MacAddress::broadcast();
    frame.payload = packet;
    m_device.send(out, frame); // reports "interface down" itself
}

void IpStack::setUdpHandler(quint16 port, UdpHandler handler)
{
    if (handler)
        m_udp.insert(port, std::move(handler));
    else
        m_udp.remove(port);
}

bool IpStack::loopbackIfLocal(const Ipv4Packet &packet)
{
    if (!isLocalAddress(packet.dst))
        return false;
    m_device.sim().schedule(0, m_device.owner(), [this, packet] { deliverLocal(nullptr, packet); });
    return true;
}

void IpStack::deliverLocal(Interface *in, const Ipv4Packet &packet)
{
    if (packet.protocol == Ipv4Packet::Udp) {
        const auto handler = m_udp.constFind(packet.dstPort);
        if (handler != m_udp.constEnd()) {
            const UdpHandler call = *handler; // the handler may replace itself
            call(in, packet);
        }
        return;
    }
    if (packet.icmp.type == IcmpMessage::EchoRequest) {
        Ipv4Packet reply;
        reply.src = packet.dst;
        reply.dst = packet.src;
        reply.ttl = m_defaultTtl;
        reply.id = nextPacketId();
        reply.icmp.type = IcmpMessage::EchoReply;
        reply.icmp.id = packet.icmp.id;
        reply.icmp.sequence = packet.icmp.sequence;
        if (originate)
            originate(reply);
        return;
    }
    // Listeners may remove themselves (or others) while being notified.
    const QList<int> ids = m_listeners.keys();
    for (int id : ids) {
        const auto it = m_listeners.constFind(id);
        if (it != m_listeners.constEnd()) {
            const IcmpListener listener = *it;
            listener(packet);
        }
    }
}

} // namespace sim
