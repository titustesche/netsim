#include "core/packets.h"

namespace sim {

PacketKind kindOf(const EthernetFrame &frame)
{
    if (frame.isArp())
        return PacketKind::Arp;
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
    QString text = QString("ICMP %1 %2 → %3 ttl=%4")
                       .arg(icmpTypeName(ip.icmp.type), ip.src.toString(), ip.dst.toString())
                       .arg(ip.ttl);
    if (!ip.icmp.isError())
        text += QString(" seq=%1").arg(ip.icmp.sequence);
    return text;
}

} // namespace sim
