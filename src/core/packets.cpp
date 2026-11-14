#include "core/packets.h"

namespace sim {

PacketKind kindOf(const EthernetFrame &frame)
{
    if (frame.isArp())
        return PacketKind::Arp;
    if (frame.ip()->protocol == Ipv4Packet::Udp)
        return PacketKind::Dhcp;
    return frame.ip()->icmp.isError() ? PacketKind::IcmpError : PacketKind::IcmpEcho;
}

QString icmpTypeName(IcmpMessage::Type type)
{
    switch (type) {
    case IcmpMessage::EchoRequest: return "Echo Request";
    case IcmpMessage::EchoReply: return "Echo Reply";
    case IcmpMessage::TimeExceeded: return "Time Exceeded";
    case IcmpMessage::DestinationUnreachable: return "Destination Unreachable";
    }
    return {};
}

QString dhcpTypeName(DhcpMessage::Type type)
{
    switch (type) {
    case DhcpMessage::Discover: return "Discover";
    case DhcpMessage::Offer: return "Offer";
    case DhcpMessage::Request: return "Request";
    case DhcpMessage::Ack: return "Ack";
    case DhcpMessage::Nak: return "Nak";
    case DhcpMessage::Release: return "Release";
    }
    return {};
}

static QString describe(const EthernetFrame &frame);

QString summary(const EthernetFrame &frame)
{
    const QString text = describe(frame);
    return frame.vlan ? QString("%1  [VLAN %2]").arg(text).arg(*frame.vlan) : text;
}

static QString describe(const EthernetFrame &frame)
{
    if (const ArpPacket *arp = frame.arp()) {
        if (arp->op == ArpPacket::Request)
            return QString("ARP Request who-has %1 tell %2").arg(arp->targetIp.toString(), arp->senderIp.toString());
        return QString("ARP Reply %1 is-at %2").arg(arp->senderIp.toString(), arp->senderMac.toString());
    }
    const Ipv4Packet &ip = *frame.ip();
    if (ip.protocol == Ipv4Packet::Udp) {
        if (ip.dhcp) {
            const DhcpMessage &d = *ip.dhcp;
            QString text = QString("DHCP %1 %2 → %3").arg(dhcpTypeName(d.type), ip.src.toString(), ip.dst.toString());
            if (d.type == DhcpMessage::Offer || d.type == DhcpMessage::Ack)
                text += QString(" offers %1/%2").arg(d.yourAddress.toString()).arg(d.prefix);
            else if (d.type == DhcpMessage::Request)
                text += QString(" wants %1").arg(d.requestedAddress.toString());
            return text;
        }
        return QString("UDP %1:%2 → %3:%4").arg(ip.src.toString()).arg(ip.srcPort).arg(ip.dst.toString()).arg(ip.dstPort);
    }
    QString text = QString("ICMP %1 %2 → %3 ttl=%4")
                       .arg(icmpTypeName(ip.icmp.type), ip.src.toString(), ip.dst.toString())
                       .arg(ip.ttl);
    if (!ip.icmp.isError())
        text += QString(" seq=%1").arg(ip.icmp.sequence);
    return text;
}

} // namespace sim
