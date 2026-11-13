#pragma once

#include "core/addresses.h"

#include <optional>
#include <variant>

namespace sim {

struct IcmpMessage {
    enum Type { EchoRequest, EchoReply, TimeExceeded, DestinationUnreachable };
    Type type = EchoRequest;
    quint16 id = 0;
    quint16 sequence = 0;
    // For error messages: identifies the packet that caused the error.
    Ipv4Address origSrc;
    Ipv4Address origDst;
    quint16 origId = 0;
    quint16 origSequence = 0;

    bool isError() const { return type == TimeExceeded || type == DestinationUnreachable; }
};

struct Ipv4Packet {
    Ipv4Address src;
    Ipv4Address dst;
    int ttl = 64;
    quint16 id = 0;
    IcmpMessage icmp;
};

struct ArpPacket {
    enum Op { Request, Reply };
    Op op = Request;
    MacAddress senderMac;
    Ipv4Address senderIp;
    MacAddress targetMac;
    Ipv4Address targetIp;
};

struct EthernetFrame {
    MacAddress src;
    MacAddress dst;
    std::optional<quint16> vlan; // reserved for 802.1Q; always empty in v0.1
    std::variant<ArpPacket, Ipv4Packet> payload;

    bool isArp() const { return std::holds_alternative<ArpPacket>(payload); }
    const ArpPacket *arp() const { return std::get_if<ArpPacket>(&payload); }
    const Ipv4Packet *ip() const { return std::get_if<Ipv4Packet>(&payload); }
};

enum class PacketKind { Arp, IcmpEcho, IcmpError };
PacketKind kindOf(const EthernetFrame &frame);
QString icmpTypeName(IcmpMessage::Type type);
// One-line human readable description, e.g. "ICMP Echo Request 10.0.0.1 → 10.0.0.2 ttl=128 seq=1".
QString summary(const EthernetFrame &frame);

} // namespace sim
